/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Volatile, destination-scoped encrypted LeaseSet authorization.
 */
#ifndef I2PD_LEASE_ACCESS_H
#define I2PD_LEASE_ACCESS_H
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include "Blinding.h"
#include "Timestamp.h"

namespace i2p::data
{
	/// Only descriptors may cross the presentation boundary. Revocation
	/// prevents future admissions. A running decrypt retains its owner.
	class LeaseAccess final
	{
	public:
		struct Descriptor
		{
			std::string alias, ticket;
			uint64_t expires = 0;
			uint8_t flag = 0;
		};
		struct Entry final
		{
			Descriptor label;
			std::string local, remote;
			std::array<uint8_t, 32> secret {};
			Entry () = default;
			Entry (const Entry &) = delete;
			Entry & operator= (const Entry &) = delete;
			~Entry () { OPENSSL_cleanse (secret.data (), secret.size ()); }
		};

		/// Reserve one read for a fresh local connection identifier.
		/// No file is opened here. At most one permit per connection
		/// may be outstanding, including queued commands.
		bool Prepare (std::string_view owner)
		{
			if (owner.empty () || owner.size () > 64 || owner.find ('\0') != owner.npos) return false;
			auto ticket = NewTicket ();
			if (ticket.empty ()) return false;
			std::lock_guard lock (m_Mutex);
			ExpireReads ();
			if (m_Reads.size () >= 16) return false;
			for (const auto & read : m_Reads)
				if (read.owner == owner || read.ticket == ticket) return false;
			m_Reads.push_back ({ std::string (owner), std::move (ticket),
				Clock::now () + std::chrono::seconds (15), false });
			return true;
		}

		/// Return the daemon-only ticket once. A failed enqueue
		/// cannot restore it. Do not send this value to the TUI.
		std::string Claim (std::string_view owner)
		{
			std::lock_guard lock (m_Mutex);
			ExpireReads ();
			for (auto & read : m_Reads)
				if (read.owner == owner && !read.claimed)
				{
					read.claimed = true;
					return read.ticket;
				}
			return {};
		}

		/// Retire before opening the fixed leaf, even on failure.
		/// No filesystem or worker call may hold the ring mutex.
		bool Consume (std::string_view ticket)
		{
			std::lock_guard lock (m_Mutex);
			ExpireReads ();
			return std::erase_if (m_Reads, [ticket] (const auto & read)
				{ return read.claimed && read.ticket == ticket; }) == 1;
		}

		/// The caller owns and scrubs the bounded binary input.
		bool Import (std::string_view input)
		{
			if (input.size () > 512 || input.size () < 34 || input[input.size () - 33] != '\n') return false;
			auto header = input.substr (0, input.size () - 33);
			const auto token = [&header] () {
				auto pos = header.find (' ');
				if (pos == header.npos) return std::string_view {};
				auto field = header.substr (0, pos);
				header.remove_prefix (pos + 1);
				return field;
			};
			if (token () != "v1") return false;
			// Validate views before copying anything from an
			// untrusted document into long-lived strings.
			const auto alias = token ();
			const auto local = token ();
			const auto remote = token ();
			const auto mode = token ();
			if (mode != "dh" && mode != "psk") return false;
			uint64_t expires = 0;
			const auto end = header.data () + header.size ();
			const auto parsed = std::from_chars (header.data (), end, expires);
			constexpr auto alphabet = "abcdefghijklmnopqrstuvwxyz234567";
			if (parsed.ec != std::errc {} || parsed.ptr != end || alias.empty () || alias.size () > 24
				|| alias.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != alias.npos
				|| local.size () != 52 || local.find_first_not_of (alphabet) != local.npos
				|| remote.size () != 56 || remote.find_first_not_of (alphabet) != remote.npos)
				return false;
			IdentHash identity {};
			if (identity.FromBase32 (local) != identity.len || identity.ToBase32 () != local || identity.IsZero ())
				return false;
			auto entry = std::make_shared<Entry> ();
			auto & label = entry->label;
			label.alias = alias;
			label.flag = mode == "dh" ? 1 : 3;
			label.expires = expires;
			entry->local = local;
			entry->remote = remote;
			BlindedPublicKey peer (entry->remote);
			if (!peer.IsValid () || !peer.RequiresClientAuth () || peer.ToB33 () != entry->remote) return false;
			std::copy_n (reinterpret_cast<const uint8_t *> (input.data () + input.size () - 32),
				entry->secret.size (), entry->secret.begin ());
			if (std::ranges::all_of (entry->secret, [] (auto b) { return !b; })) return false;
			label.ticket = NewTicket ();
			if (label.ticket.empty ()) return false;
			std::lock_guard lock (m_Mutex);
			const auto now = Prune ();
			if (label.expires <= now || m_Entries.size () >= 16) return false;
			for (const auto & item : m_Entries)
				if (item->label.alias == label.alias || item->label.ticket == label.ticket
					|| (item->local == entry->local && item->remote == entry->remote)) return false;
			m_Entries.push_back (std::move (entry));
			return true;
		}

		/// Match today's store key, never a cached previous-day mapping.
		std::shared_ptr<const Entry> Acquire (const IdentHash & local,
			const BlindedPublicKey & peer, const IdentHash & store)
		{
			if (!peer.IsValid () || !peer.RequiresClientAuth () || store.IsZero () || peer.GetStoreHash () != store)
				return {};
			const auto name = local.ToBase32 (), remote = peer.ToB33 ();
			std::lock_guard lock (m_Mutex);
			Prune ();
			for (const auto & item : m_Entries)
				if (item->local == name && item->remote == remote) return item;
			return {};
		}

		std::vector<Descriptor> List ()
		{
			std::lock_guard lock (m_Mutex);
			Prune ();
			std::vector<Descriptor> result;
			for (const auto & item : m_Entries) result.push_back (item->label);
			return result;
		}
		bool Revoke (std::string_view ticket)
		{
			std::lock_guard lock (m_Mutex);
			return std::erase_if (m_Entries, [ticket] (const auto & e) { return e->label.ticket == ticket; }) != 0;
		}
		void Clear ()
		{
			std::lock_guard lock (m_Mutex);
			m_Entries.clear ();
			m_Reads.clear ();
		}

	private:
		using Clock = std::chrono::steady_clock;
		struct ReadPermit
		{
			std::string owner, ticket;
			Clock::time_point deadline;
			bool claimed;
		};
		static std::string NewTicket ()
		{
			std::array<unsigned char, 16> bytes {};
			if (RAND_bytes (bytes.data (), 16) != 1) return {};
			constexpr auto hex = "0123456789abcdef";
			std::string ticket;
			ticket.reserve (32);
			for (auto b : bytes)
			{
				ticket += hex[b >> 4];
				ticket += hex[b & 15];
			}
			return ticket;
		}
		void ExpireReads ()
		{
			const auto now = Clock::now ();
			std::erase_if (m_Reads, [now] (const auto & read) { return read.deadline <= now; });
		}
		std::vector<ReadPermit> m_Reads;
		uint64_t Prune ()
		{
			ExpireReads ();
			const auto now = util::GetSecondsSinceEpoch ();
			std::erase_if (m_Entries, [now] (const auto & e) { return e->label.expires <= now; });
			return now;
		}
		std::mutex m_Mutex;
		std::vector<std::shared_ptr<const Entry>> m_Entries;
	};

	LeaseAccess & GetLeaseAccess ();
}
#endif
