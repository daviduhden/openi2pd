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
	/// Process-local aggregate counters. An empty queue has no age.
	struct QueueHealth
	{
		size_t depth = 0, peak = 0, limit = 0;
		uint64_t rejected = 0, completed = 0, polls = 0;
		std::chrono::milliseconds oldest {}, lastWait {}, sinceProgress {};
		bool stalled () const { return depth && oldest >= std::chrono::seconds (10)
			&& sinceProgress >= std::chrono::seconds (10); }
	};

	/// Mutex-protected FIFO for nullable, copyable elements. Waiting is
	/// notification-based rather than a queue-nonempty predicate;
	/// consumers must recheck both their stop condition and the queue
	/// after wakeup.
	template <typename Element, size_t Capacity = 0, typename Clock = std::chrono::steady_clock> class Queue
	{
	public:
		/// Unbounded insertion is unavailable for instrumented queues.
		void Put (Element e) requires (Capacity == 0)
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
		bool PutIfBelow (Element e, size_t limit)
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			if constexpr (Capacity > 0)
				if (limit > Capacity) limit = Capacity;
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

		void Put (std::list<Element> & list) requires (Capacity == 0)
		{
			if (!list.empty ())
			{
				std::unique_lock<std::mutex> l (m_QueueMutex);
				m_Queue.splice (m_Queue.end (), list);
				m_NonEmpty.notify_one ();
			}
		}

		/// Wait at most once for notification and return the next element.
		/// @return nullptr if woken without an element, including a spurious
		///         wake.
		Element GetNext ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			auto el = GetNonThreadSafe ();
			if (!el)
			{
				m_NonEmpty.wait (l);
				el = GetNonThreadSafe ();
			}
			return el;
		}

		/// As GetNext(), with a timed wait. Despite the legacy parameter
		/// name, usec is interpreted as milliseconds.
		Element GetNextWithTimeout (int usec)
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			auto el = GetNonThreadSafe ();
			if (!el)
			{
				m_NonEmpty.wait_for (l, std::chrono::milliseconds (usec));
				el = GetNonThreadSafe ();
			}
			return el;
		}

		void Wait ()
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			m_NonEmpty.wait (l);
		}

		/// Wait for a notification without checking queue contents.
		/// @param sec Whole seconds in the wait duration.
		/// @param usec Additional milliseconds (legacy name).
		/// @return False on timeout; true can also indicate a spurious wake.
		bool Wait (int sec, int usec)
		{
			std::unique_lock<std::mutex> l (m_QueueMutex);
			if constexpr (Capacity > 0) Increment (m_Health.polls);
			return m_NonEmpty.wait_for (l, std::chrono::seconds (sec) + std::chrono::milliseconds (usec))
				!= std::cv_status::timeout;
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
		std::optional<QueueHealth> Health () const requires (Capacity > 0)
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

		void WakeUp () { m_NonEmpty.notify_all (); };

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
		static auto Millis (typename Clock::duration elapsed)
		{
			return std::chrono::duration_cast<std::chrono::milliseconds> (elapsed);
		}

		static void Increment (uint64_t & value, uint64_t count = 1)
		{
			constexpr auto maximum = (std::numeric_limits<uint64_t>::max) ();
			value = maximum - value < count ? maximum : value + count;
		}

		void RecordDrain (size_t count) requires (Capacity > 0)
		{
			if (!count) return;
			m_Last = Clock::now ();
			m_Health.lastWait = Millis (*m_Last - m_Times[m_Head]);
			Increment (m_Health.completed, count);
			m_Head = (m_Head + count) % Capacity;
		}

		QueueHealth m_Health;
		std::array<typename Clock::time_point, Capacity> m_Times {};
		std::optional<typename Clock::time_point> m_Last;
		size_t m_Head = 0;
		std::list<Element> m_Queue;
		mutable std::mutex m_QueueMutex;
		std::condition_variable m_NonEmpty;
	};
}
}

#endif
