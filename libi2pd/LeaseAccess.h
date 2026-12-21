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
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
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
			auto entry = std::make_shared<Entry> ();
			auto & label = entry->label;
			label.alias = token ();
			entry->local = token ();
			entry->remote = token ();
			const auto mode = token ();
			if (mode != "dh" && mode != "psk") return false;
			label.flag = mode == "dh" ? 1 : 3;
			const auto end = header.data () + header.size ();
			const auto parsed = std::from_chars (header.data (), end, label.expires);
			constexpr auto alphabet = "abcdefghijklmnopqrstuvwxyz234567";
			if (parsed.ec != std::errc {} || parsed.ptr != end || label.alias.empty () || label.alias.size () > 24
				|| label.alias.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos
				|| entry->local.size () != 52 || entry->local.find_first_not_of (alphabet) != std::string::npos
				|| entry->remote.size () != 56 || entry->remote.find_first_not_of (alphabet) != std::string::npos)
				return false;
			BlindedPublicKey peer (entry->remote);
			if (!peer.IsValid () || !peer.RequiresClientAuth () || peer.ToB33 () != entry->remote) return false;
			std::copy_n (reinterpret_cast<const uint8_t *> (input.data () + input.size () - 32),
				entry->secret.size (), entry->secret.begin ());
			if (std::ranges::all_of (entry->secret, [] (auto b) { return !b; })) return false;
			std::array<unsigned char, 16> random {};
			if (RAND_bytes (random.data (), 16) != 1) return false;
			constexpr auto hex = "0123456789abcdef";
			for (auto b : random)
			{
				label.ticket += hex[b >> 4];
				label.ticket += hex[b & 15];
			}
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
		}

	private:
		uint64_t Prune ()
		{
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
