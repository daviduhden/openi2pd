/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: util.
 *
 * Provides allocation pools (single-threaded and mutex-protected), asio
 * worker service wrappers, RAII helpers, the Mapping option codec and
 * network utilities such as MTU discovery, interface lookup and
 * local/reserved/Yggdrasil range checks.
 *
 */

#ifndef UTIL_H
#define UTIL_H

#include <inttypes.h>
#include <atomic>
#include <string>
#include <map>
#include <functional>
#include <memory>
#include <optional>
#include <mutex>
#include <thread>
#include <utility>
#include <charconv>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <concepts>
#include <span>
#include <stdexcept>
#include <string_view>
#include <boost/asio.hpp>
#include "AddressFormat.h"
#include "MemoryPressure.h"

namespace i2p
{
namespace util
{

	template <class T> class MemoryPool
	{
	protected:
		static T * Next (T * slot) noexcept
		{
			T * next;
			std::memcpy (&next, static_cast<const void *> (slot), sizeof (next));
			return next;
		}

		static void Free (T * slot) noexcept
		{
			if constexpr (alignof (T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
				::operator delete (slot, std::align_val_t (alignof (T)));
			else
				::operator delete (slot);
		}

		static void CleanUp (T * head) noexcept
		{
			while (head)
			{
				auto old = head;
				head = Next (head);
				Free (old);
			}
		}

	private:
		/*
		 * Shared free-list state. Returned owners retain a shared_ptr to
		 * this state, so their deleters remain valid after the pool object
		 * itself is destroyed. The mutex also protects cleanup during
		 * concurrent deferred destruction.
		 */
		struct State
		{
			~State () noexcept { MemoryPool<T>::CleanUp (m_Head); }
			State () = default;
			State (const State &) = delete;
			State & operator= (const State &) = delete;
			T * m_Head = nullptr;
			size_t m_Size = 0;
			mutable std::mutex m_Mutex;
		};

	protected:
		static T * PopLocked (State & state) noexcept
		{
			if (!state.m_Head) return nullptr;
			--state.m_Size;
			return std::exchange (state.m_Head, Next (state.m_Head));
		}

		static T * DetachLocked (State & state) noexcept
		{
			state.m_Size = 0;
			return std::exchange (state.m_Head, nullptr);
		}

		// Detach the entire free chain on pressure escalation.
		// A full steady-state cache discards only the new slot.
		static T * RecycleLocked (State & state, T * slot) noexcept
		{
			static_assert (sizeof (T) >= sizeof (T *));
			const auto limit = RouterMemoryPressure ().Retention (MAX_CACHED);
			if (state.m_Size < limit)
			{
				std::memcpy (static_cast<void *> (slot), &state.m_Head, sizeof (state.m_Head));
				state.m_Head = slot;
				++state.m_Size;
				return nullptr;
			}
			T * retired = state.m_Size > limit ? DetachLocked (state) : nullptr;
			std::memcpy (static_cast<void *> (slot), &retired, sizeof (retired));
			return slot;
		}

		static void ReleaseState (State & state, T * t) noexcept
		{
			if (!t) return;
			t->~T ();
			T * retired;
			{
				std::lock_guard<std::mutex> l (state.m_Mutex);
				retired = RecycleLocked (state, t);
			}
			CleanUp (retired);
		}

		template <typename... Args> static T * Construct (T * slot, Args &&... args)
		{
			if (!slot) return new T (std::forward<Args> (args)...);
			try
			{
				return ::new (static_cast<void *> (slot)) T (std::forward<Args> (args)...);
			}
			catch (...)
			{
				Free (slot);
				throw;
			}
		}

		static constexpr size_t MAX_CACHED = 256;

		std::shared_ptr<State> m_State;

	public:
		MemoryPool ()
			: m_State (std::make_shared<State> ())
		{
		}
		~MemoryPool () { CleanUp (); }
		MemoryPool (const MemoryPool &) = delete;
		MemoryPool & operator= (const MemoryPool &) = delete;

		void CleanUp () { CleanUp (Detach ()); }

		template <typename... TArgs> T * Acquire (TArgs &&... args)
		{
			return Construct (Pop (), std::forward<TArgs> (args)...);
		}

		void Release (T * t) { ReleaseState (*m_State, t); }

		/*
		 * Typed pool deleter. The shared state keeps the free list and
		 * its lock alive after the pool object is destroyed.
		 */
		struct Deleter
		{
			explicit Deleter (std::shared_ptr<State> state) noexcept
				: state (std::move (state))
			{
			}
			Deleter (const Deleter &) = default;
			Deleter (Deleter &&) noexcept = default;
			Deleter & operator= (const Deleter &) = default;
			Deleter & operator= (Deleter &&) noexcept = default;
			void operator() (T * value) const noexcept
			{
				if (!value) return;
				if (state)
					MemoryPool<T>::ReleaseState (*state, value);
				else
					value->~T ();
			}

		private:
			std::shared_ptr<State> state;
		};

		template <typename... TArgs> std::unique_ptr<T, Deleter> AcquireUnique (TArgs &&... args)
		{
			return std::unique_ptr<T, Deleter> (Acquire (std::forward<TArgs> (args)...), Deleter (m_State));
		}

		/// Acquire with shared ownership. The returned object retains the
		/// shared pool state, so it may outlive this pool object safely.
		template <typename... TArgs> std::shared_ptr<T> AcquireShared (TArgs &&... args)
		{
			return std::shared_ptr<T> (Acquire (std::forward<TArgs> (args)...), Deleter (m_State));
		}

	protected:
		T * Pop () noexcept
		{
			std::lock_guard<std::mutex> l (m_State->m_Mutex);
			return PopLocked (*m_State);
		}

		T * Detach () noexcept
		{
			std::lock_guard<std::mutex> l (m_State->m_Mutex);
			return DetachLocked (*m_State);
		}

		T * Recycle (T * slot) noexcept
		{
			std::lock_guard<std::mutex> l (m_State->m_Mutex);
			return RecycleLocked (*m_State, slot);
		}

		size_t CachedSize () const noexcept
		{
			std::lock_guard<std::mutex> l (m_State->m_Mutex);
			return m_State->m_Size;
		}
	};

	template <class T> class MemoryPoolMt : private MemoryPool<T>
	{
	public:
		using Deleter = typename MemoryPool<T>::Deleter;

		MemoryPoolMt () { }
		/// Acquire from the shared pool. The locked section only pops a
		/// cached object; construction of a new object happens outside the
		/// mutex, so a slow constructor cannot block other threads and a
		/// throwing constructor does not leave the pool locked.
		template <typename... TArgs> T * AcquireMt (TArgs &&... args)
		{
			return this->Acquire (std::forward<TArgs> (args)...);
		}

		void ReleaseMt (T * t) { this->Release (t); }

		void ReleaseMt (T ** arr, size_t num)
		{
			if (!arr || !num) return;
			// Bulk releases are uncommon; free them directly rather than
			// bypassing the bounded single-object cache accounting.
			for (size_t i = 0; i < num; i++)
			{
				T * t = arr[i];
				if (!t) continue;
				t->~T ();
				this->Free (t);
			}
		}

		template <template <typename, typename...> class C, typename... R> void ReleaseMt (const C<T *, R...> & c)
		{
			for (auto & it : c)
			{
				T * t = it;
				if (!t) continue;
				t->~T ();
				this->Free (t);
			}
		}

		template <typename... TArgs> std::shared_ptr<T> AcquireSharedMt (TArgs &&... args)
		{
			return this->AcquireShared (std::forward<TArgs> (args)...);
		}

		void CleanUpMt () { this->CleanUp (); }
	};

	class RunnableService
	{
	protected:
		RunnableService (const std::string & name)
			: m_Name (name)
			, m_IsRunning (false)
		{
		}
		// The base destructor stops and joins the worker. Derived services
		// must not leave a joinable thread behind; this is the explicit safe
		// contract for objects whose Stop() was never called.
		virtual ~RunnableService ()
		{
			if (m_Thread && m_Thread->joinable () && m_Thread->get_id () == std::this_thread::get_id ())
			{
				// Destruction from the service's own handler: detaching avoids
				// std::terminate and is the only safe option here.
				m_Thread->detach ();
				m_Thread.reset ();
			}
			else
				StopIOService ();
		}

		auto & GetIOService () { return m_Service; }
		bool IsRunning () const { return m_IsRunning.load (std::memory_order_relaxed); }

		/// Keep an idle executor runnable until StopIOService releases work.
		/// Restart only after the preceding worker has been joined.
		/// Callers serialize lifecycle operations across control threads.
		void StartIOService ();
		/// Stop immediately, or drain admitted work when stopService is false.
		/// Producers must quiesce before requesting a drain. A self-stop
		/// leaves the thread joinable for a later external StopIOService.
		void StopIOService (bool stopService = true);

		void SetName (std::string_view name);

	private:
		void Run ();

	private:
		std::string m_Name;
		std::atomic<bool> m_IsRunning;
		std::mutex m_LifecycleMutex;
		std::unique_ptr<std::thread> m_Thread;
		boost::asio::io_context m_Service;
		// Guard mutation is serialized with start/stop, not with handlers.
		using WorkGuard = boost::asio::executor_work_guard<boost::asio::io_context::executor_type>;
		std::optional<WorkGuard> m_RunWork;
	};

	class RunnableServiceWithWork : public RunnableService
	{
	protected:
		RunnableServiceWithWork (const std::string & name)
			: RunnableService (name)
			, m_Work (boost::asio::make_work_guard (GetIOService ()))
		{
		}

		void StopWorkAndFinishTasks (); // let all outstanding tasks finish and terminate

	private:
		boost::asio::executor_work_guard<boost::asio::io_context::executor_type> m_Work;
	};

	void SetThreadName (const char * name);

	/// Decode UTF-8 bytes with Java String/CharsetDecoder replacement
	/// semantics: malformed sequences become U+FFFD and supplementary
	/// characters become UTF-16 surrogate pairs.
	std::u16string DecodeUTF8ToUTF16 (std::string_view text);
	/// Compare UTF-8 byte strings by the UTF-16 code units Java String
	/// receives from them, matching String.compareTo order.
	int CompareUTF16 (std::string_view left, std::string_view right);

	struct MappingKeyLess
	{
		using is_transparent = void;
		bool operator() (std::string_view left, std::string_view right) const
		{
			return CompareUTF16 (left, right) < 0;
		}
	};

	/// I2P Mapping option codec. The wire form is a 2-byte big-endian
	/// body size followed by entries of `len(name) name '=' len(value)
	/// value ';'`, with 1-byte lengths. Encoding is ordered by key in
	/// Java String.compareTo (UTF-16 code unit) order.
	class Mapping
	{
	public:
		Mapping () = default;
		// Delegate first so a throwing insertion still wipes every
		// previously copied value during constructor unwinding.
		Mapping (const Mapping & other)
			: Mapping ()
		{
			for (const auto & [key, value] : other.m_Options) Insert (key, value);
		}
		Mapping (Mapping &&) = default;
		~Mapping () { CleanUp (); }
		Mapping & operator= (Mapping other) noexcept
		{
			// Destroy the previous values through the same wiping path.
			m_Options.swap (other.m_Options);
			return *this;
		}
		Mapping (std::initializer_list<std::pair<const std::string, std::string>> options)
			: Mapping ()
		{
			for (const auto & [key, value] : options) Insert (key, value);
		}

		/// Parse a 2-byte length-prefixed Mapping. Returns 0 for null or
		/// short input, 2 for an incomplete body, otherwise the prefix
		/// plus the declared body length even for malformed entries.
		/// Tolerates malformed and duplicate entries; pre-validate the
		/// wire bytes when strict rejection is required.
		size_t FromBuffer (const uint8_t * buf, size_t len);
		/// Parse a counted body without its 2-byte prefix. Returns the
		/// declared `size` when `len >= size` (0 when `size` is zero),
		/// stopping at the first malformed entry while keeping earlier
		/// entries. Duplicate keys keep the first value.
		size_t FromBuffer (size_t size, const uint8_t * buf, size_t len); //without 2 bytes size
		/// Encode complete options in key order until the next option
		/// does not fit, write the prefix for the emitted body and
		/// return bytes written. The output needs at least 2 bytes and
		/// must not alias stored strings.
		size_t ToBuffer (uint8_t * buf, size_t len) const;

		/// Full wire length, including the two-byte prefix.
		/// An unrepresentable field or body returns nullopt.
		[[nodiscard]] std::optional<size_t> EncodedSize () const;
		/// Encode every option or leave the output untouched.
		/// The output must not alias this mapping's strings.
		/// Keep the mapping immutable throughout the call.
		[[nodiscard]] std::optional<size_t> ToBufferExact (std::span<uint8_t> output) const;

		std::string_view operator[] (std::string_view param) const;
		bool Insert (std::string_view param, std::string_view value);
		bool Contains (std::string_view param) const;
		/// Erase owned value bytes before releasing storage. Source strings,
		/// read frames and any external copies have separate owners.
		void CleanUp () noexcept;
		bool IsEmpty () const { return m_Options.empty (); }

		static std::string_view ExtractString (const uint8_t * buf, size_t len);
		static size_t WriteString (std::string_view str, uint8_t * buf, size_t len);
		static size_t WriteOption (std::string_view param, std::string_view value, uint8_t * buf, size_t len);

		/// Consume one whole value. Missing and malformed options leave the
		/// caller's default intact. Use Contains to distinguish those cases.
		template <typename T> bool Get (std::string_view param, T & value) const
		{
			const auto s = (*this)[param];
			if (s.empty ()) return false;
			T parsed { };
			const auto end = s.data () + s.size ();
			const auto result = std::from_chars (s.data (), end, parsed);
			if (result.ec != std::errc { } || result.ptr != end) return false;
			value = parsed;
			return true;
		}
		bool Get (std::string_view param, bool & value) const
		{
			auto s = (*this)[param];
			if (s.empty ()) return false;
			return GetBoolParamValue (s, value);
		}
		template <typename T> bool Put (std::string_view param, T value)
		{
			return Insert (param, std::to_string (value));
		}

	private:
		static bool GetBoolParamValue (std::string_view s, bool & value);

	private:
		std::map<std::string, std::string, MappingKeyLess> m_Options;

	public:
		const decltype (m_Options) & GetOptions () const { return m_Options; }
	};

	namespace detail
	{
		/*
		 * Adapt a trusted random-byte source to a 32-bit seed.
		 * The source must fill every byte before returning true. False or
		 * an exception aborts seeding; partial output is never published.
		 * Zero is a valid seed. The callable is per invocation, so tests
		 * need no process-global provider hook or replacement generator.
		 * @param fill Trusted source accepting the complete seed byte span.
		 * @return The provider's 32-bit result, widened without truncation.
		 * @throws std::runtime_error If the source reports failure.
		 * Source exceptions propagate without publishing partial output.
		 */
		template <typename Fill>
			requires std::predicate<Fill &, std::span<std::byte>>
		uint_fast32_t RequireRandomSeed (Fill && fill)
		{
			uint32_t seed = 0;
			if (!std::invoke (fill, std::as_writable_bytes (std::span { &seed, 1 })))
				throw std::runtime_error ("CSPRNG seed unavailable");
			return static_cast<uint_fast32_t> (seed);
		}
	}

	/// Obtain a provider-generated 32-bit seed, including zero.
	/// Throws std::runtime_error if provider randomness is unavailable;
	/// callers must abort initialization or the current operation. Global
	/// constructor failure terminates startup rather than using a clock.
	uint_fast32_t GetRngSeed ();

	// Bounded, NUL-terminating copy for fixed platform buffers. Returns
	// the required source length (like strlcpy) without reading past the
	// view.
	inline std::size_t CopyString (char * destination, std::size_t capacity, std::string_view source) noexcept
	{
		const std::size_t required = source.size ();
		if (!destination || capacity == 0) return required;
		const std::size_t copied = required < capacity - 1 ? required : capacity - 1;
		if (copied) std::memcpy (destination, source.data (), copied);
		destination[copied] = '\0';
		return required;
	}

	namespace net
	{
		/// SOCKS address fields cannot carry an interface scope. Apply the
		/// same rule to literals, DNS results and numeric relay addresses.
		inline bool IsProxyUnicast (const boost::asio::ip::address & address)
		{
			if (address.is_unspecified () || address.is_multicast ()) return false;
			if (address.is_v4 ()) return address.to_v4 ().to_uint () != UINT32_MAX;
			const auto v6 = address.to_v6 ();
			return !v6.scope_id () && !v6.is_v4_mapped ();
		}

		int GetMTU (const boost::asio::ip::address & localAddress);
		int GetMaxMTU (const boost::asio::ip::address_v6 & localAddress); // check tunnel broker for ipv6 address
		const boost::asio::ip::address GetInterfaceAddress (const std::string & ifname, bool ipv6 = false);
		boost::asio::ip::address_v6 GetYggdrasilAddress ();
		boost::asio::ip::address_v6 GetClearnetIPV6Address ();
		bool IsLocalAddress (const boost::asio::ip::address & addr);
		bool IsInReservedRange (const boost::asio::ip::address & host);
		bool IsYggdrasilAddress (const boost::asio::ip::address & addr);
		bool IsPortInReservedRange (const uint16_t port) noexcept;
	}
}
}

#endif
