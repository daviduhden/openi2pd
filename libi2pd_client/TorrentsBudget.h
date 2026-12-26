/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsBudget.
 *
 * Header-only layered transfer-rate helpers for the native torrent
 * engine. All state is owned by the tunnel service thread; the helpers
 * perform no I/O, allocation, locking or waiting.
 */

#ifndef TORRENTS_BUDGET_H__
#define TORRENTS_BUDGET_H__

#include <algorithm>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <system_error>

namespace i2p
{
namespace torrents
{
	// Must match Torrents.h REQUEST_BLOCK_SIZE and TransferLimits::MaxKiB.
	inline constexpr size_t TORRENT_BUDGET_BLOCK_SIZE = 16 * 1024;
	inline constexpr uint32_t TORRENT_BUDGET_MAX_KIB = 1024 * 1024;

	/// Configuration-only layered limits for one torrents tunnel.
	/// Rates are unsigned KiB/s; zero means unlimited. These options are
	/// not part of the limits-v1 persisted record and have no migration.
	struct LayeredTransferLimits
	{
		uint32_t torrentDownloadKiB = 0, torrentUploadKiB = 0;
		uint32_t peerDownloadKiB = 0, peerUploadKiB = 0;
		static constexpr uint32_t MaxKiB = TORRENT_BUDGET_MAX_KIB;
		constexpr bool Limited () const noexcept
		{
			return torrentDownloadKiB || torrentUploadKiB || peerDownloadKiB || peerUploadKiB;
		}
		/// Parse four required unsigned decimal strings. Each value must
		/// be in 0..MaxKiB; empty, signed, non-decimal and oversized
		/// operands fail closed independently.
		static std::optional<LayeredTransferLimits> Parse (std::string_view torrentDownload,
			std::string_view torrentUpload, std::string_view peerDownload, std::string_view peerUpload)
		{
			const auto read = [] (std::string_view text, uint32_t & result)
			{
				if (text.empty () || text.size () > 10) return false;
				const auto end = text.data () + text.size ();
				auto [ptr, error] = std::from_chars (text.data (), end, result);
				return error == std::errc { } && ptr == end;
			};
			LayeredTransferLimits limits;
			if (!read (torrentDownload, limits.torrentDownloadKiB)
				|| !read (torrentUpload, limits.torrentUploadKiB)
				|| !read (peerDownload, limits.peerDownloadKiB)
				|| !read (peerUpload, limits.peerUploadKiB)
				|| limits.torrentDownloadKiB > MaxKiB || limits.torrentUploadKiB > MaxKiB
				|| limits.peerDownloadKiB > MaxKiB || limits.peerUploadKiB > MaxKiB)
				return std::nullopt;
			return limits;
		}
	};

	/// Service-thread token bucket mirroring TransferBudget conventions:
	/// capacity is max(16 KiB, rate * 1 s) in byte-milliseconds, credit
	/// starts full and zero rate is unlimited. Refill is monotonic (equal
	/// or older clock samples are ignored) and bounds elapsed time to
	/// 16 s so arithmetic cannot overflow. Charge never refunds credit, so
	/// canceled or failed work retains its debit.
	class LayeredTransferBudget
	{
	public:
		explicit LayeredTransferBudget (uint32_t kib = 0) noexcept { Configure (kib); }
		/// Set a rate for a fresh or reset budget with full credit.
		void Configure (uint32_t kib) noexcept
		{
			m_Rate = static_cast<uint64_t> (kib) * 1024;
			m_Capacity = std::max<uint64_t> (TORRENT_BUDGET_BLOCK_SIZE, m_Rate) * 1000;
			m_Credit = m_Capacity;
			m_Last.reset ();
		}
		/// Discard retained credit on stop/remove/disconnect; rate stays.
		void Reset () noexcept
		{
			m_Credit = m_Capacity;
			m_Last.reset ();
		}
		bool Limited () const noexcept { return m_Rate != 0; }
		/// Rate edit: refill under the old rate, then cap retained credit
		/// at the new capacity. Toggling a limit never mints extra credit.
		void SetLimit (uint32_t kib, uint64_t now) noexcept
		{
			Refill (now);
			const uint64_t rate = static_cast<uint64_t> (kib) * 1024;
			const uint64_t capacity = std::max<uint64_t> (TORRENT_BUDGET_BLOCK_SIZE, rate) * 1000;
			m_Rate = rate;
			m_Capacity = capacity;
			m_Credit = std::min (m_Credit, m_Capacity);
		}
		void Refill (uint64_t now) noexcept
		{
			if (m_Last && now <= *m_Last) return;
			if (m_Last && Limited ())
			{
				const uint64_t elapsed = std::min<uint64_t> (now - *m_Last, 16000);
				const uint64_t room = m_Capacity - m_Credit;
				// Bound the product before multiplying; m_Rate is nonzero.
				const uint64_t gain = elapsed > room / m_Rate ? room : elapsed * m_Rate;
				m_Credit += gain;
			}
			m_Last = now;
		}
		bool Ready () const noexcept
		{
			return !Limited () || m_Credit >= TORRENT_BUDGET_BLOCK_SIZE * 1000;
		}
		/// A valid block is 1..REQUEST_BLOCK_SIZE bytes. Unlimited budgets
		/// accept it without accounting; limited ones require full credit.
		bool CanCharge (size_t length) const noexcept
		{
			if (!length || length > TORRENT_BUDGET_BLOCK_SIZE) return false;
			if (!Limited ()) return true;
			return length * 1000 <= m_Credit;
		}
		bool Charge (size_t length) noexcept
		{
			if (!CanCharge (length)) return false;
			if (Limited ()) m_Credit -= length * 1000;
			return true;
		}

	private:
		uint64_t m_Rate = 0, m_Capacity = 0, m_Credit = 0;
		std::optional<uint64_t> m_Last;
	};

	template <typename Budget>
	concept TorrentChargeableBudget = requires (const Budget & constant, Budget & mutableBudget, size_t length)
	{
		{ constant.Limited () } -> std::same_as<bool>;
		{ constant.Ready () } -> std::same_as<bool>;
		{ constant.CanCharge (length) } -> std::same_as<bool>;
		{ mutableBudget.Charge (length) } -> std::same_as<bool>;
		mutableBudget.Refill (uint64_t { });
	};

	template <typename... Budgets>
	requires (sizeof...(Budgets) > 0 && (TorrentChargeableBudget<Budgets> && ...))
	inline bool AnyTorrentBudgetLimited (const Budgets &... budgets) noexcept
	{
		return (budgets.Limited () || ...);
	}

	template <typename... Budgets>
	requires (sizeof...(Budgets) > 0 && (TorrentChargeableBudget<Budgets> && ...))
	inline bool TorrentBudgetsReady (const Budgets &... budgets) noexcept
	{
		return (budgets.Ready () && ...);
	}

	template <typename... Budgets>
	requires (sizeof...(Budgets) > 0 && (TorrentChargeableBudget<Budgets> && ...))
	inline void RefillTorrentBudgets (uint64_t now, Budgets &... budgets) noexcept
	{
		(budgets.Refill (now), ...);
	}

	/// Refill and charge session -> torrent -> peer layers atomically.
	/// Every layer is checked before any debit, so refusal at a lower
	/// layer leaves all credits unchanged. Callers run on the tunnel
	/// service thread; length is the actual applied block length.
	template <typename... Budgets>
	requires (sizeof...(Budgets) > 0 && (TorrentChargeableBudget<Budgets> && ...))
	inline bool TryChargeTorrentBudgets (uint64_t now, size_t length, Budgets &... budgets) noexcept
	{
		if (!length || length > TORRENT_BUDGET_BLOCK_SIZE) return false;
		RefillTorrentBudgets (now, budgets...);
		if (!(budgets.CanCharge (length) && ...)) return false;
		bool charged = true;
		// Comma fold debits every prechecked layer; never short-circuit.
		((charged = budgets.Charge (length) && charged), ...);
		return charged;
	}
}
}

#endif
