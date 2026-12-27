/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Queue.
 *
 * Thread-safe FIFO queue built on std::list, a mutex and a condition
 * variable, with blocking, timed and non-blocking dequeue, bulk splice
 * insertion and queue swapping. Put() is unbounded, so callers that
 * need backpressure use PutIfBelow(); Get() and Peek() return nullptr
 * when empty.
 *
 */

#ifndef QUEUE_H__
#define QUEUE_H__

#include <list>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
#include <mutex>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <utility>

namespace i2p
{
namespace util
{
	/// Per-role wait and execution histograms. Keep the current
	/// monotonic minute and five predecessors. Snapshots are
	/// approximate under concurrent updates and contain no IDs.
	class OperationLatency
	{
	public:
		using Clock = std::chrono::steady_clock;
		struct Summary
		{
			// Upper bounds in ms. 60001 means over one minute.
			uint64_t count = 0;
			unsigned p50 = 0, p95 = 0;
		};
		struct Snapshot
		{
			Summary wait, run;
		};

	private:
		friend struct OperationLatencyTestAccess;
		static constexpr std::array<unsigned, 14> ceilings { 0, 1, 2, 5, 10, 25, 50, 100, 250, 500, 1000, 5000, 60000,
			60001 };
		using Bins = std::array<std::atomic<uint64_t>, ceilings.size ()>;
		struct Histogram
		{
			std::array<Bins, 6> minutes { };

			static uint64_t Minute (Clock::time_point now) noexcept
			{
				return static_cast<uint64_t> (
					std::chrono::duration_cast<std::chrono::minutes> (now.time_since_epoch ()).count ());
			}

			void Record (Clock::time_point start, Clock::time_point now) noexcept
			{
				if (now < start) return;
				const auto ms = std::chrono::ceil<std::chrono::milliseconds> (now - start).count ();
				size_t bin = 0;
				while (bin + 1 < ceilings.size () && ms > ceilings[bin]) ++bin;
				const auto minute = Minute (now);
				auto & cell = minutes[minute % minutes.size ()][bin];
				// Publish epoch and saturating count together. Late
				// writers must not overwrite a newer minute.
				auto old = cell.load (std::memory_order_relaxed);
				for (;;)
				{
					const auto epoch = old >> 32;
					if (epoch > minute || (epoch == minute && static_cast<uint32_t> (old) == UINT32_MAX)) return;
					const auto next = epoch == minute ? old + 1 : (minute << 32) | 1;
					if (cell.compare_exchange_weak (old, next, std::memory_order_relaxed)) return;
				}
			}

			Summary Read (Clock::time_point now) const noexcept
			{
				const auto minute = Minute (now);
				std::array<uint64_t, ceilings.size ()> counts { };
				Summary result;
				for (const auto & bins : minutes)
					for (size_t i = 0; i < bins.size (); ++i)
					{
						const auto cell = bins[i].load (std::memory_order_relaxed);
						const auto epoch = cell >> 32;
						if (epoch > minute || minute - epoch >= minutes.size ()) continue;
						counts[i] += static_cast<uint32_t> (cell);
						result.count += static_cast<uint32_t> (cell);
					}
				uint64_t cumulative = 0;
				for (size_t i = 0; i < counts.size (); ++i)
				{
					cumulative += counts[i];
					if (cumulative * 100 < result.count * 50) continue;
					if (cumulative - counts[i] < (result.count + 1) / 2) result.p50 = ceilings[i];
					if (cumulative * 100 >= result.count * 95)
					{
						result.p95 = ceilings[i];
						break;
					}
				}
				return result;
			}
		};
		Histogram m_Wait, m_Run;

	public:
		/// The operation borrows this recorder until scope exit.
		/// Include failed executions. Exclude canceled queued work.
		class Operation
		{
		public:
			Operation (OperationLatency & owner, Clock::time_point queued) noexcept
				: m_Owner (owner)
				, m_Start (Clock::now ())
			{
				m_Owner.m_Wait.Record (queued, m_Start);
			}
			Operation (const Operation &) = delete;
			Operation & operator= (const Operation &) = delete;
			~Operation () { m_Owner.m_Run.Record (m_Start, Clock::now ()); }

		private:
			OperationLatency & m_Owner;
			Clock::time_point m_Start;
		};

		/// Read both histograms relative to a single clock sample.
		Snapshot Read (Clock::time_point now = Clock::now ()) const noexcept
		{
			return { m_Wait.Read (now), m_Run.Read (now) };
		}
	};

	/// Process-local aggregate counters. An empty queue has no age.
	struct QueueHealth
	{
		size_t depth = 0, peak = 0, limit = 0;
		uint64_t rejected = 0, completed = 0, polls = 0;
		std::chrono::milliseconds oldest { }, lastWait { }, sinceProgress { };
		uint64_t pressureRejected = 0;
		bool stalled () const
		{
			return depth && oldest >= std::chrono::seconds (10) && sinceProgress >= std::chrono::seconds (10);
		}
	};

	/// Mutex-protected FIFO for nullable, copyable elements. Legacy
	/// Wait calls ignore spurious notifications when queued elements
	/// exist. WaitForData also observes the owner's running state.
	template <typename Element, size_t Capacity = 0, typename Clock = std::chrono::steady_clock> class Queue
	{
	public:
		/// Unbounded insertion is unavailable for instrumented queues.
		void Put (Element e)
			requires (Capacity == 0)
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			m_Queue.push_back (std::move (e));
			m_NonEmpty.notify_one ();
		}

		/*
		 * Enqueue only while the queue is below an explicit limit. The size
		 * check and insertion are one critical section, so concurrent
		 * producers cannot exceed the limit. Returns false when the record
		 * was rejected. The argument is passed by value, so an rvalue
		 * supplied by the caller has already been moved from even when
		 * admission fails.
		 */
		bool PutIfBelow (Element e, size_t limit, std::chrono::milliseconds ageLimit = { })
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			if constexpr (Capacity > 0)
			{
				if (limit > Capacity) limit = Capacity;
				if (ageLimit.count () > 0 && UnderPressureLocked (ageLimit))
				{
					Increment (m_Health.pressureRejected);
					Increment (m_Health.rejected);
					return false;
				}
			}
			if (m_Queue.size () >= limit)
			{
				if constexpr (Capacity > 0) Increment (m_Health.rejected);
				return false;
			}
			m_Queue.push_back (std::move (e));
			if constexpr (Capacity > 0)
			{
				const auto count = m_Queue.size ();
				m_Times[(m_Head + count - 1) % Capacity] = Clock::now ();
				if (count > m_Health.peak) m_Health.peak = count;
			}
			m_NonEmpty.notify_one ();
			return true;
		}

		void Put (std::list<Element> & list)
			requires (Capacity == 0)
		{
			if (!list.empty ())
			{
				std::unique_lock<std::mutex> l (m_QueueMutex);
				m_Queue.splice (m_Queue.end (), list);
				m_NonEmpty.notify_one ();
			}
		}

		/// Wait for an element and return the next one. Spurious wakes
		/// are ignored while the queue is empty.
		Element GetNext ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			m_NonEmpty.wait (l, [this] { return !m_Queue.empty (); });
			return GetNonThreadSafe ();
		}

		/// As GetNext(), with a timed wait. Despite the legacy parameter
		/// name, usec is interpreted as milliseconds. Data queued before
		/// the call is returned immediately.
		Element GetNextWithTimeout (int usec)
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			if (!m_NonEmpty.wait_for (l, std::chrono::milliseconds (usec), [this] { return !m_Queue.empty (); }))
				return nullptr;
			return GetNonThreadSafe ();
		}

		/// Wait until an element is queued; returns immediately when the
		/// queue is already non-empty.
		void Wait ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			m_NonEmpty.wait (l, [this] { return !m_Queue.empty (); });
		}

		/// Wait for queued data without an owner running predicate.
		/// Spurious notifications are ignored until data exists or the
		/// timeout expires. Use WaitForData() for worker loops that also
		/// stop on an owner flag.
		/// @param sec Whole seconds in the wait duration.
		/// @param usec Additional milliseconds (legacy name).
		/// @return True when the queue is non-empty, including data queued
		///         before the call; false on timeout with an empty queue.
		bool Wait (int sec, int usec)
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			if constexpr (Capacity > 0) Increment (m_Health.polls);
			return m_NonEmpty.wait_for (
				l, std::chrono::seconds (sec) + std::chrono::milliseconds (usec), [this] { return !m_Queue.empty (); });
		}

		/// Wait for existing or arriving work until timeout or stop.
		/// The owner keeps running alive and calls WakeForStop after
		/// clearing it. A stopped queue retains its work for teardown.
		bool WaitForData (std::chrono::milliseconds timeout, const std::atomic<bool> & running)
		{
			std::unique_lock lock (m_QueueMutex);
			if constexpr (Capacity > 0) Increment (m_Health.polls);
			m_NonEmpty.wait_for (lock, timeout, [&] { return !running.load () || !m_Queue.empty (); });
			return running.load () && !m_Queue.empty ();
		}

		/// Pair the external stop transition with the wait predicate.
		/// A notification between the predicate and sleep cannot vanish.
		void WakeForStop ()
		{
			std::lock_guard lock (m_QueueMutex);
			m_NonEmpty.notify_all ();
		}

		/// Use one age threshold per queue. Critical work can bypass
		/// the admission pause by omitting the PutIfBelow age limit.
		bool UnderPressure (std::chrono::milliseconds limit)
			requires (Capacity > 0)
		{
			std::lock_guard lock (m_QueueMutex);
			return UnderPressureLocked (limit);
		}

		/// Clear the previous run's hold after closing and draining.
		void ResetPressure ()
			requires (Capacity > 0)
		{
			std::lock_guard lock (m_QueueMutex);
			m_ResumeAfter.reset ();
		}

		bool IsEmpty ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			return m_Queue.empty ();
		}

		size_t GetSize () const
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			return m_Queue.size ();
		}

		/// Never wait for the producer. Absence means contention.
		std::optional<QueueHealth> Health () const
			requires (Capacity > 0)
		{
			std::unique_lock lock (m_QueueMutex, std::try_to_lock);
			if (!lock) return std::nullopt;
			auto result = m_Health;
			result.limit = Capacity;
			result.depth = m_Queue.size ();
			if (result.depth)
			{
				const auto now = Clock::now ();
				result.oldest = Millis (now - m_Times[m_Head]);
				result.sinceProgress = m_Last ? Millis (now - *m_Last) : result.oldest;
			}
			return result;
		}

		/// Notify waiters under the queue mutex so a predicate check and
		/// sleep cannot lose the notification.
		void WakeUp ()
		{
			std::lock_guard lock (m_QueueMutex);
			m_NonEmpty.notify_all ();
		}

		Element Get ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			return GetNonThreadSafe ();
		}

		Element Peek ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			return GetNonThreadSafe (true);
		}

		/// Swap out all currently queued elements, discarding the output
		/// list's previous contents before transferring the FIFO to it.
		void GetWholeQueue (std::list<Element> & queue)
		{
			if (!queue.empty ())
			{
				std::list<Element> newQueue;
				queue.swap (newQueue);
			}
			{
				std::unique_lock<std::mutex> l (m_QueueMutex);
				if constexpr (Capacity > 0) RecordDrain (m_Queue.size ());
				m_Queue.swap (queue);
			}
		}

	private:
		Element GetNonThreadSafe (bool peek = false)
		{
			if (!m_Queue.empty ())
			{
				auto el = m_Queue.front ();
				if (!peek)
				{
					if constexpr (Capacity > 0) RecordDrain (1);
					m_Queue.pop_front ();
				}
				return el;
			}
			return nullptr;
		}

	private:
		bool UnderPressureLocked (std::chrono::milliseconds limit)
			requires (Capacity > 0)
		{
			const auto now = Clock::now ();
			const auto age = m_Queue.empty () ? std::chrono::milliseconds::zero () : Millis (now - m_Times[m_Head]);
			// A stalled head represents sustained delay. Hold for one
			// second and wait for half the threshold before reopening.
			if (age > limit)
				m_ResumeAfter = now + std::chrono::seconds (1);
			else if (m_ResumeAfter && now >= *m_ResumeAfter && age <= limit / 2)
				m_ResumeAfter.reset ();
			return m_ResumeAfter.has_value ();
		}

		static auto Millis (typename Clock::duration elapsed)
		{
			return std::chrono::duration_cast<std::chrono::milliseconds> (elapsed);
		}

		static void Increment (uint64_t & value, uint64_t count = 1)
		{
			constexpr auto maximum = (std::numeric_limits<uint64_t>::max) ();
			value = maximum - value < count ? maximum : value + count;
		}

		void RecordDrain (size_t count)
			requires (Capacity > 0)
		{
			if (!count) return;
			m_Last = Clock::now ();
			m_Health.lastWait = Millis (*m_Last - m_Times[m_Head]);
			Increment (m_Health.completed, count);
			m_Head = (m_Head + count) % Capacity;
		}

		QueueHealth m_Health;
		std::array<typename Clock::time_point, Capacity> m_Times { };
		std::optional<typename Clock::time_point> m_Last;
		std::optional<typename Clock::time_point> m_ResumeAfter;
		size_t m_Head = 0;
		std::list<Element> m_Queue;
		mutable std::mutex m_QueueMutex;
		std::condition_variable m_NonEmpty;
	};
}
}

#endif
