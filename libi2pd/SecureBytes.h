/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SecureBytes.
 *
 * Move/copy-safe byte container for secret material. Every owning
 * buffer wipes its complete allocated capacity with OPENSSL_cleanse
 * before reallocation, shrink, assignment, clear, move, and
 * destruction. No implicit conversions to std::vector or std::string
 * are provided, so secrets cannot silently enter a container whose
 * unused capacity is never scrubbed.
 */

#ifndef I2PD_SECURE_BYTES_H__
#define I2PD_SECURE_BYTES_H__

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <openssl/crypto.h>

namespace i2p
{
/// Borrow a fixed-size stack buffer for the current scope. Declare the
/// guard immediately after the array and before handing it to a provider.
/// Clear() shortens the useful lifetime of a result. The destructor also
/// covers partial writes, exceptions and subsequent reuse of the array.
template<std::size_t N>
class [[nodiscard]] ScopedByteCleanse final
{
public:
	explicit ScopedByteCleanse (uint8_t (&bytes)[N]) noexcept: m_Bytes (bytes) {}
	ScopedByteCleanse (const ScopedByteCleanse &) = delete;
	ScopedByteCleanse & operator= (const ScopedByteCleanse &) = delete;
	~ScopedByteCleanse () noexcept { Clear (); }

	void Clear () const noexcept { OPENSSL_cleanse (m_Bytes, N); }

private:
	uint8_t (&m_Bytes)[N];
};

/// RAII owner for secret byte buffers.
///
/// The container owns a contiguous buffer with explicit size and
/// capacity. Bytes beyond size() are always zero. Copies allocate an
/// independent buffer; move construction and assignment copy into
/// fresh storage and cleanse the source's entire capacity so the
/// moved-from object retains no secret. Allocation failures throw
/// std::bad_alloc or std::length_error (above MAX_CAPACITY) and leave
/// both operands unchanged. Mutating operations provide the strong
/// exception guarantee. Destructors, clear(), Wipe() and swap() are
/// noexcept.
///
/// Exceptions and diagnostics never contain buffer contents. No
/// implicit conversion to std::vector or std::string exists. The
/// wipe observer is a deterministic test hook that receives only the
/// zeroed backing pointer and the cleansed capacity.
class SecureBytes
{
public:
	using value_type = uint8_t;
	using size_type = std::size_t;
	using difference_type = std::ptrdiff_t;
	using reference = uint8_t &;
	using const_reference = const uint8_t &;
	using pointer = uint8_t *;
	using const_pointer = const uint8_t *;
	using iterator = uint8_t *;
	using const_iterator = const uint8_t *;
	using WipeObserver = void (*) (const uint8_t *, std::size_t) noexcept;
	static constexpr std::size_t MAX_CAPACITY = 16u * 1024u * 1024u; // 16 MiB

	SecureBytes () noexcept = default;
	explicit SecureBytes (std::size_t count) { AssignFill (count, 0); }
	SecureBytes (const uint8_t * data, std::size_t count) { AssignRaw (data, count); }
	template <typename InputIt>
		requires std::forward_iterator<InputIt>
	SecureBytes (InputIt first, InputIt last)
	{
		AssignRange (first, last);
	}
	SecureBytes (const SecureBytes & other) { AssignRaw (other.m_Data.get (), other.m_Size); }
	SecureBytes (SecureBytes && other) { SecureMoveFrom (other); }
	~SecureBytes () noexcept { WipeAndRelease (); }

	SecureBytes & operator= (const SecureBytes & other)
	{
		if (this != &other) AssignRaw (other.m_Data.get (), other.m_Size);
		return *this;
	}
	SecureBytes & operator= (SecureBytes && other)
	{
		if (this != &other) SecureMoveAssign (other);
		return *this;
	}

	pointer data () noexcept { return m_Data.get (); }
	const_pointer data () const noexcept { return m_Data.get (); }
	size_type size () const noexcept { return m_Size; }
	size_type capacity () const noexcept { return m_Capacity; }
	bool empty () const noexcept { return m_Size == 0; }
	static constexpr size_type max_size () noexcept { return MAX_CAPACITY; }

	iterator begin () noexcept { return m_Data.get (); }
	iterator end () noexcept { return m_Data ? m_Data.get () + m_Size : nullptr; }
	const_iterator begin () const noexcept { return m_Data.get (); }
	const_iterator end () const noexcept { return m_Data ? m_Data.get () + m_Size : nullptr; }
	const_iterator cbegin () const noexcept { return begin (); }
	const_iterator cend () const noexcept { return end (); }

	reference operator[] (std::size_t index) noexcept { return m_Data[index]; }
	const_reference operator[] (std::size_t index) const noexcept { return m_Data[index]; }
	reference at (std::size_t index)
	{
		CheckIndex (index);
		return m_Data[index];
	}
	const_reference at (std::size_t index) const
	{
		CheckIndex (index);
		return m_Data[index];
	}

	/// Borrowed view of the logical bytes; empty for an empty buffer.
	std::span<const uint8_t> view () const noexcept
	{
		if (!m_Size) return { };
		return { m_Data.get (), m_Size };
	}
	std::span<uint8_t> mutable_view () noexcept
	{
		if (!m_Size) return { };
		return { m_Data.get (), m_Size };
	}
	std::string_view as_string_view () const noexcept
	{
		if (!m_Size) return { };
		return { reinterpret_cast<const char *> (m_Data.get ()), m_Size };
	}

	/// Replace the contents with a fresh copy; the previous full
	/// capacity is cleansed before the old allocation is released.
	void assign (const uint8_t * data, std::size_t count) { AssignRaw (data, count); }
	void assign (std::size_t count, uint8_t value) { AssignFill (count, value); }
	void assign (std::string_view text) { AssignRaw (reinterpret_cast<const uint8_t *> (text.data ()), text.size ()); }
	template <typename InputIt>
		requires std::forward_iterator<InputIt>
	void assign (InputIt first, InputIt last)
	{
		AssignRange (first, last);
	}

	/// Resize the logical extent. A shrink reallocates and wipes the
	/// complete previous capacity while preserving the kept prefix.
	void resize (std::size_t count) { Resize (count, 0); }
	void resize (std::size_t count, uint8_t value) { Resize (count, value); }

	/// Wipe the complete capacity and set size to zero; capacity is
	/// retained so reused space starts zeroed.
	void clear () noexcept { Wipe (); }

	/// Explicitly wipe the complete capacity, including unused tail
	/// bytes, and leave the object empty with its capacity retained.
	void Wipe () noexcept
	{
		WipeBuffer ();
		m_Size = 0;
	}

	/// Grow capacity without changing size. Reallocation wipes the
	/// previous complete capacity first.
	void reserve (std::size_t newCapacity)
	{
		if (newCapacity <= m_Capacity) return;
		CheckedCapacity (newCapacity);
		const size_type oldSize = m_Size;
		auto fresh = AllocateZeroed (newCapacity);
		if (oldSize) std::memcpy (fresh.get (), m_Data.get (), oldSize);
		WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = oldSize;
		m_Capacity = newCapacity;
	}

	/// Release unused capacity after cleansing the previous complete
	/// capacity.
	void shrink_to_fit ()
	{
		if (m_Capacity <= m_Size) return;
		if (!m_Size)
		{
			WipeAndRelease ();
			return;
		}
		const size_type oldSize = m_Size;
		CheckedCapacity (oldSize);
		auto fresh = AllocateZeroed (oldSize);
		std::memcpy (fresh.get (), m_Data.get (), oldSize);
		WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = oldSize;
		m_Capacity = oldSize;
	}

	/// Append bytes. Reallocation cleanses the previous full capacity
	/// before releasing it; overlapping input is copied before wiping.
	void append (const uint8_t * data, std::size_t count)
	{
		if (!count) return;
		if (!data) throw std::invalid_argument ("SecureBytes null append");
		const size_type oldSize = m_Size;
		if (count > MAX_CAPACITY - oldSize) throw std::length_error ("SecureBytes capacity limit");
		const size_type newSize = oldSize + count;
		if (newSize > m_Capacity)
		{
			auto fresh = AllocateZeroed (newSize);
			if (oldSize) std::memcpy (fresh.get (), m_Data.get (), oldSize);
			std::memcpy (fresh.get () + oldSize, data, count);
			WipeAndRelease ();
			m_Data = std::move (fresh);
			m_Size = newSize;
			m_Capacity = newSize;
		}
		else
		{
			std::memmove (m_Data.get () + oldSize, data, count);
			m_Size = newSize;
		}
	}
	void push_back (uint8_t value) { append (&value, 1); }

	/// Exchange ownership without copying or cleansing; both objects
	/// remain valid and own the other's previous buffer.
	void swap (SecureBytes & other) noexcept
	{
		using std::swap;
		swap (m_Data, other.m_Data);
		swap (m_Size, other.m_Size);
		swap (m_Capacity, other.m_Capacity);
	}
	friend void swap (SecureBytes & lhs, SecureBytes & rhs) noexcept { lhs.swap (rhs); }

	bool equals (std::span<const uint8_t> other) const noexcept
	{
		return m_Size == other.size () && (!m_Size || std::memcmp (m_Data.get (), other.data (), m_Size) == 0);
	}
	friend bool operator== (const SecureBytes & lhs, const SecureBytes & rhs) noexcept
	{
		return lhs.m_Size == rhs.m_Size
			&& (!lhs.m_Size || std::memcmp (lhs.m_Data.get (), rhs.m_Data.get (), lhs.m_Size) == 0);
	}
	friend bool operator!= (const SecureBytes & lhs, const SecureBytes & rhs) noexcept { return !(lhs == rhs); }

	/// Install or clear the deterministic test observer. The observer
	/// is invoked after cleansing, with the backing pointer and the
	/// complete capacity; it must not log or retain the bytes.
	static void SetWipeObserverForTest (WipeObserver observer) noexcept
	{
		s_WipeObserver.store (observer, std::memory_order_release);
	}

private:
	static void CheckedCapacity (std::size_t count)
	{
		if (count > MAX_CAPACITY) throw std::length_error ("SecureBytes capacity limit");
	}
	void CheckIndex (std::size_t index) const
	{
		if (index >= m_Size) throw std::out_of_range ("SecureBytes index out of range");
	}
	static std::unique_ptr<uint8_t[]> AllocateZeroed (std::size_t count)
	{
		if (!count) return { };
		return std::unique_ptr<uint8_t[]> (new uint8_t[count]());
	}
	static void NotifyWipe (const uint8_t * data, std::size_t capacity) noexcept
	{
		if (auto observer = s_WipeObserver.load (std::memory_order_acquire)) observer (data, capacity);
	}
	void WipeBuffer () noexcept
	{
		if (!m_Data || !m_Capacity) return;
		OPENSSL_cleanse (m_Data.get (), m_Capacity);
		NotifyWipe (m_Data.get (), m_Capacity);
	}
	void WipeAndRelease () noexcept
	{
		WipeBuffer ();
		m_Data.reset ();
		m_Size = 0;
		m_Capacity = 0;
	}
	void AssignRaw (const uint8_t * data, std::size_t count)
	{
		if (count && !data) throw std::invalid_argument ("SecureBytes null data");
		CheckedCapacity (count);
		auto fresh = AllocateZeroed (count);
		if (count) std::memcpy (fresh.get (), data, count);
		WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = count;
		m_Capacity = count;
	}
	void AssignFill (std::size_t count, uint8_t value)
	{
		CheckedCapacity (count);
		auto fresh = AllocateZeroed (count);
		if (count) std::memset (fresh.get (), value, count);
		WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = count;
		m_Capacity = count;
	}
	template <typename InputIt> void AssignRange (InputIt first, InputIt last)
	{
		if (first == last)
		{
			AssignRaw (nullptr, 0);
			return;
		}
		const auto distance = std::distance (first, last);
		if (distance < 0) throw std::invalid_argument ("SecureBytes invalid range");
		const auto count = static_cast<size_type> (distance);
		CheckedCapacity (count);
		auto fresh = AllocateZeroed (count);
		size_type index = 0;
		try
		{
			for (; first != last; ++first) fresh[index++] = static_cast<uint8_t> (*first);
		}
		catch (...)
		{
			OPENSSL_cleanse (fresh.get (), count);
			throw;
		}
		WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = count;
		m_Capacity = count;
	}
	void Resize (std::size_t count, uint8_t value)
	{
		if (count == m_Size) return;
		if (count > m_Size && count <= m_Capacity)
		{
			std::memset (m_Data.get () + m_Size, value, count - m_Size);
			m_Size = count;
			return;
		}
		if (!count)
		{
			clear ();
			return;
		}
		CheckedCapacity (count);
		if (count < m_Size)
		{
			auto fresh = AllocateZeroed (count);
			std::memcpy (fresh.get (), m_Data.get (), count);
			WipeAndRelease ();
			m_Data = std::move (fresh);
			m_Size = count;
			m_Capacity = count;
			return;
		}
		auto fresh = AllocateZeroed (count);
		if (m_Size) std::memcpy (fresh.get (), m_Data.get (), m_Size);
		if (value != 0 && count > m_Size) std::memset (fresh.get () + m_Size, value, count - m_Size);
		WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = count;
		m_Capacity = count;
	}
	void SecureMoveFrom (SecureBytes & other)
	{
		// Copy first so a source capacity is cleansed on every move.
		const size_type transferred = other.m_Size;
		auto fresh = AllocateZeroed (transferred);
		if (transferred) std::memcpy (fresh.get (), other.m_Data.get (), transferred);
		other.WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = transferred;
		m_Capacity = transferred;
	}
	void SecureMoveAssign (SecureBytes & other)
	{
		// Both the destination's old secret and the source's capacity
		// are cleansed before this object takes the fresh copy.
		auto fresh = AllocateZeroed (other.m_Size);
		if (other.m_Size) std::memcpy (fresh.get (), other.m_Data.get (), other.m_Size);
		const size_type transferred = other.m_Size;
		WipeAndRelease ();
		other.WipeAndRelease ();
		m_Data = std::move (fresh);
		m_Size = transferred;
		m_Capacity = transferred;
	}

	inline static std::atomic<WipeObserver> s_WipeObserver { nullptr };
	std::unique_ptr<uint8_t[]> m_Data;
	size_type m_Size = 0;
	size_type m_Capacity = 0;
};

template <typename Allocator>
bool operator== (const SecureBytes & lhs, const std::vector<uint8_t, Allocator> & rhs) noexcept
{
	return lhs.size () == rhs.size () && (!lhs.size () || std::memcmp (lhs.data (), rhs.data (), lhs.size ()) == 0);
}

template <typename Allocator>
bool operator== (const std::vector<uint8_t, Allocator> & lhs, const SecureBytes & rhs) noexcept
{
	return rhs == lhs;
}

template <typename Allocator>
bool operator!= (const SecureBytes & lhs, const std::vector<uint8_t, Allocator> & rhs) noexcept
{
	return !(lhs == rhs);
}

template <typename Allocator>
bool operator!= (const std::vector<uint8_t, Allocator> & lhs, const SecureBytes & rhs) noexcept
{
	return !(lhs == rhs);
}
} // namespace i2p

#endif
