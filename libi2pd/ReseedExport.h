/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Shared public RouterInfo export policy and ZIP writer extracted
 * from tools/reseed.hpp. No filesystem authority is required here.
 */
#ifndef OPENI2PD_RESEED_EXPORT_H
#define OPENI2PD_RESEED_EXPORT_H

#include <chrono>
#include <cstdint>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include <zlib.h>

#include "AddressFormat.h"
#include "Blocklist.h"
#include "Random.h"
#include "RouterInfo.h"
#include "util.h"
#include "version.h"

namespace i2p::data::bootstrap
{
	inline constexpr size_t Minimum = 50;
	inline constexpr size_t MaxBytes = 63 * 1024;

	// Use a direct, public IPv4 subset. A parser-discarded address
	// makes the whole descriptor unsuitable for verbatim sharing.
	template <typename Policy> bool Eligible (const data::RouterInfo & peer, std::span<const uint8_t> bytes,
		uint64_t now, std::set<std::string> & hosts, Policy permits)
	{
		if (peer.IsUnreachable () || !peer.GetRouterIdentity () || peer.IsHidden ()
			|| (peer.GetCaps () & data::RouterInfo::eUnreachable) || peer.HasSSUIntroducers ()
			|| !peer.IsPublished (true) || peer.GetVersion () < MAKE_VERSION_NUMBER (0, 9, 59)
			|| peer.GetBandwidthCap () == 'K' || peer.GetCongestion () == data::RouterInfo::eRejectAll
			|| peer.GetTimestamp () > now || now - peer.GetTimestamp () > 60 * 60 * 1000ULL)
			return false;
		const size_t countOffset = peer.GetRouterIdentity ()->GetFullLen () + 8;
		auto addresses = peer.GetAddresses ();
		if (!addresses || countOffset >= bytes.size ()) return false;
		std::set<const data::RouterInfo::Address *> seen;
		std::set<std::string> current;
		for (const auto & address : *addresses)
		{
			if (!address || !seen.insert (address.get ()).second) continue;
			if (!address->published || !address->port || address->host.is_unspecified ()
				|| util::net::IsInReservedRange (address->host) || !permits (*address)) return false;
			const auto host = util::net::FormatAddress (address->host);
			if (host.empty () || hosts.contains (host)) return false;
			current.insert (host);
		}
		if (current.empty () || seen.size () != bytes[countOffset]) return false;
		hosts.merge (current);
		return true;
	}

	// ZIP32, stored entries with a fixed DOS epoch. Never include a
	// source pathname, filesystem time, user name or archive comment.
	class Archive
	{
		public:
			size_t Count () const { return count; }
			void Add (const std::string & hash, std::span<const uint8_t> bytes)
			{
				const std::string name = "routerInfo-" + hash + ".dat";
				const auto crc = static_cast<uint32_t> (crc32 (0, bytes.data (), static_cast<uInt> (bytes.size ())));
				const auto offset = static_cast<uint32_t> (output.size ());
				for (auto * target : { &output, &index })
				{
					const bool central = target == &index;
					Put (*target, central ? 0x02014b50 : 0x04034b50);
					if (central) Put (*target, 20, 2);
					Put (*target, 20, 2);
					Put (*target, 0); // flags, method
					Put (*target, 0x00210000); // 1980-01-01
					Put (*target, crc);
					Put (*target, static_cast<uint32_t> (bytes.size ()));
					Put (*target, static_cast<uint32_t> (bytes.size ()));
					Put (*target, static_cast<uint32_t> (name.size ())); // name, no extra
					if (central)
					{
						Put (*target, 0); // comment length, disk
						Put (*target, 0, 2); // internal attributes
						Put (*target, 0); // external attributes
						Put (*target, offset);
					}
					target->append (name);
				}
				output.append (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
				++count;
			}
			std::string Finish () &&
			{
				const auto start = static_cast<uint32_t> (output.size ());
				output.append (index);
				Put (output, 0x06054b50);
				Put (output, 0);
				Put (output, count, 2);
				Put (output, count, 2);
				Put (output, static_cast<uint32_t> (index.size ()));
				Put (output, start);
				Put (output, 0, 2);
				return std::move (output);
			}
		private:
			static void Put (std::string & target, uint32_t value, unsigned width = 4)
			{
				for (unsigned i = 0; i < width; ++i)
				{
					target.push_back (static_cast<char> (value & 255));
					value >>= 8;
				}
			}
			uint32_t count = 0;
			std::string output, index;
	};

	/// Build a bounded random sample of resident, signed records.
	/// Exclude the caller's identity before copying any local buffer.
	/// Require an exact snapshot match after independent verification.
	/// Empty means no complete sample. Provider exceptions propagate.
	inline std::string Sample (const IdentHash & self, std::vector<std::shared_ptr<const RouterInfo>> peers,
		uint64_t now)
	{
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (1);
		if (peers.size () > 8192 || peers.size () < Minimum) return {};
		std::set<std::string> hosts, identities;
		Archive zip;
		size_t remaining = MaxBytes - 22;
		while (!peers.empty () && zip.Count () < Minimum)
		{
			if (std::chrono::steady_clock::now () >= deadline) return {};
			const auto index = crypto::RandomBelow (static_cast<uint32_t> (peers.size ()));
			auto candidate = peers[index];
			if (index != peers.size () - 1) peers[index] = std::move (peers.back ());
			peers.pop_back ();
			if (!candidate || !candidate->GetRouterIdentity () || candidate->GetIdentHash () == self ||
				candidate->IsUnreachable () || IsOperatorBlockedRouter (candidate->GetIdentHash ()) ||
				IsRuntimeRouterBanned (candidate->GetIdentHash ())) continue;
			auto copy = candidate->CopyBuffer ();
			if (!copy || !copy->GetBufferLen ()) continue;
			const auto hash = candidate->GetIdentHashBase64 ();
			const size_t cost = 30 + 46 + 2 * (11 + hash.size () + 4) + copy->GetBufferLen ();
			if (cost > remaining || identities.contains (hash)) continue;
			const std::span<const uint8_t> bytes (copy->data (), copy->GetBufferLen ());
			RouterInfo verified (bytes.data (), bytes.size ());
			if (verified.IsUnreachable () || !verified.GetRouterIdentity () ||
				verified.GetIdentHash () != candidate->GetIdentHash () ||
				verified.GetTimestamp () != candidate->GetTimestamp ()) continue;
			if (!Eligible (verified, bytes, now, hosts, [] (const auto & address)
			{
				if (IsOperatorBlockedAddress (address.host)) return false;
				if (address.host.is_v4 ())
					return (address.host.to_v4 ().to_uint () & 0xfffe0000U) != 0xc6120000U;
				// Only global unicast. Exclude transition and
				// documentation prefixes even on a dual-stack peer.
				const auto b = address.host.to_v6 ().to_bytes ();
				return !address.host.to_v6 ().scope_id () && (b[0] & 0xe0) == 0x20 &&
					!(b[0] == 0x20 && b[1] == 0x02) &&
					!(b[0] == 0x20 && b[1] == 1 && b[2] == 0 && b[3] == 0) &&
					!(b[0] == 0x3f && b[1] == 0xff && (b[2] & 0xf0) == 0);
			})) continue;
			remaining -= cost;
			identities.insert (hash);
			zip.Add (hash, bytes);
		}
		if (zip.Count () != Minimum) return {};
		auto result = std::move (zip).Finish ();
		if (result.size () != MaxBytes - remaining) return {};
		return result;
	}
}
#endif
