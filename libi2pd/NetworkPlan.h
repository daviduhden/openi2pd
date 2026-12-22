/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Closed, non-secret startup policy for transport and exploration.
 */
#ifndef OPENI2PD_NETWORK_PLAN_H
#define OPENI2PD_NETWORK_PLAN_H
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace i2p::util
{
	/// Closed transport/exploration plan. `values` follows `keys`;
	/// `low`/`high` are inclusive Parse limits. `revision` is an
	/// opaque revision number, not a timestamp.
	struct NetworkPlan
	{
		static constexpr std::array keys { "transport.inboundkib", "transport.outboundkib",
			"transport.burstkib", "exploratory.inbound.length", "exploratory.outbound.length",
			"exploratory.inbound.quantity", "exploratory.outbound.quantity" };
		static constexpr std::array low { 0u, 0u, 128u, 1u, 1u, 1u, 1u };
		static constexpr std::array high { 1048576u, 1048576u, 65536u, 7u, 8u, 16u, 16u };
		uint32_t revision = 0;
		std::array<uint32_t, 7> values {};
		bool operator== (const NetworkPlan &) const = default;

		/// Canonical slash-delimited revision and seven decimals. Parse
		/// rejects leading zeros, empty fields, out-of-range values and
		/// extra or missing separators, so only Encode's spelling of a
		/// valid plan round-trips.
		std::string Encode () const
		{
			auto result = std::to_string (revision);
			for (auto value : values)
			{
				result.push_back ('/');
				result += std::to_string (value);
			}
			return result;
		}

		static std::optional<NetworkPlan> Parse (std::string_view wire)
		{
			NetworkPlan plan;
			if (wire.empty () || wire.size () > 128) return {};
			for (size_t i = 0; i <= keys.size (); ++i)
			{
				auto end = wire.find ('/');
				if ((end == wire.npos) != (i == keys.size ())) return {};
				auto field = wire.substr (0, end);
				if (field.empty () || (field.size () > 1 && field.front () == '0')) return {};
				auto & value = i ? plan.values[i - 1] : plan.revision;
				const auto * last = field.data () + field.size ();
				auto result = std::from_chars (field.data (), last, value);
				if (result.ec != std::errc {} || result.ptr != last) return {};
				if (i && (value < low[i - 1] || value > high[i - 1])) return {};
				if (end != wire.npos) wire.remove_prefix (end + 1);
			}
			return plan;
		}

		/// Leave a fifth for overhead. Zero never becomes a recommendation
		/// for unlimited throughput.
		static constexpr uint32_t Recommend (uint32_t declaredKiB)
		{
			return declaredKiB > high[0] || !declaredKiB ? 0 : declaredKiB - declaredKiB / 5;
		}
	};
	/// The previous revision is data for review, never a write token.
	struct NetworkPlanHistory
	{
		NetworkPlan pending;
		std::optional<NetworkPlan> previous;
		bool operator== (const NetworkPlanHistory &) const = default;

		std::string Encode () const
		{
			return previous ? pending.Encode () + "|" + previous->Encode () : pending.Encode ();
		}

		/// Single records are the original on-disk form; a history is
		/// `pending|previous`, where the previous revision is exactly
		/// pending minus one and pending must be nonzero.
		static std::optional<NetworkPlanHistory> Parse (std::string_view text)
		{
			if (text.size () > 128) return {};
			const auto split = text.find ('|');
			const auto plan = NetworkPlan::Parse (text.substr (0, split));
			if (!plan || !plan->revision) return {};
			NetworkPlanHistory result { *plan, {} };
			if (split != text.npos)
			{
				result.previous = NetworkPlan::Parse (text.substr (split + 1));
				if (!result.previous || result.previous->revision != plan->revision - 1) return {};
			}
			return result;
		}
	};
}
#endif
