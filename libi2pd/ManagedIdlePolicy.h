/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: managed client idle thresholds.
 */
#ifndef I2PD_MANAGED_IDLE_POLICY_H
#define I2PD_MANAGED_IDLE_POLICY_H

#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace i2p::client
{
	/// Local profile v4. Zero disables the corresponding phase.
	struct ManagedIdlePolicy
	{
		uint32_t reduceSeconds = 0, suspendSeconds = 0;

		std::string Encode () const
		{
			return "|" + std::to_string (reduceSeconds) + "|" + std::to_string (suspendSeconds);
		}

		/// Validate the envelope and idle fields before forwarding.
		/// The client owner validates the complete route and revision.
		static std::optional<ManagedIdlePolicy> Parse (std::string_view text)
		{
			if (!text.starts_with ("v4|") || text.size () > 320 ||
				text.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.|")
					!= text.npos) return {};
			std::array<std::string_view, 19> fields {};
			for (auto & field : fields)
			{
				const auto end = text.find ('|');
				field = text.substr (0, end);
				if (field.empty ()) return {};
				if (end == text.npos)
				{
					if (&field != &fields.back ()) return {};
				}
				else
				{
					if (&field == &fields.back ()) return {};
					text.remove_prefix (end + 1);
				}
			}
			const auto type = fields[4];
			if (type != "client" && type != "ircclient" && type != "socks" && type != "socksirc"
				&& type != "connectclient" && type != "httpproxy") return {};
			auto seconds = [] (std::string_view field, uint32_t & out)
			{
				if (field.size () > 5 || (field.size () > 1 && field.front () == '0')) return false;
				const auto end = field.data () + field.size ();
				const auto [ptr, error] = std::from_chars (field.data (), end, out);
				return error == std::errc {} && ptr == end && (!out || (out >= 30 && out <= 86400));
			};
			ManagedIdlePolicy policy;
			if (!seconds (fields[17], policy.reduceSeconds) || !seconds (fields[18], policy.suspendSeconds)
				|| (policy.suspendSeconds && policy.suspendSeconds <= policy.reduceSeconds)) return {};
			return policy;
		}
	};
}
#endif
