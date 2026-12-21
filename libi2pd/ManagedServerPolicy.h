/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: public service and HTTP fields of managed server profiles.
 */
#ifndef I2PD_MANAGED_SERVER_POLICY_H
#define I2PD_MANAGED_SERVER_POLICY_H

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace i2p::client
{
	/// Public v3 fields shared by the control and profile parsers.
	/// Server identity, revision and route checks remain daemon-owned.
	struct ManagedServerPolicy
	{
		uint16_t total = 6, perOrigin = 0;
		uint32_t window = 60, originBan = 1200, totalBan = 0;
		std::vector<std::string> records;
		bool operator== (const ManagedServerPolicy &) const = default;

		/// Return the canonical suffix, including its initial bar.
		std::string Encode () const
		{
			auto text = "|" + std::to_string (total) + "|" + std::to_string (perOrigin)
				+ "|" + std::to_string (window) + "|" + std::to_string (originBan)
				+ "|" + std::to_string (totalBan) + "|";
			if (records.empty ()) text.push_back ('-');
			for (const auto & pair : records)
			{
				if (text.back () != '|') text.push_back (',');
				text += pair;
			}
			return text;
		}

		/// Check the full envelope and return an owned policy.
		/// No option name is interpreted as a configuration key.
		static std::optional<ManagedServerPolicy> Parse (std::string_view text)
		{
			if (!text.starts_with ("v3|") || text.size () > 1024) return {};
			constexpr std::string_view label =
				"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
			std::array<std::string_view, 23> fields;
			for (size_t i = 0; i < fields.size (); ++i)
			{
				auto end = text.find ('|');
				if ((end == text.npos) != (i == fields.size () - 1)) return {};
				fields[i] = text.substr (0, end);
				if (fields[i].empty () || (i < 17 && fields[i].find_first_not_of (label) != text.npos)) return {};
				if (end != text.npos) text.remove_prefix (end + 1);
			}
			const auto kind = fields[4];
			const bool http = kind == "http" || kind == "httpbidirserver";
			if ((!http && kind != "server" && kind != "irc") || fields[7] != "-" || fields[8] != "1") return {};
			auto number = [] (std::string_view field, auto & out)
			{
				if (field.size () > 1 && field.front () == '0') return false;
				const auto end = field.data () + field.size ();
				const auto [ptr, error] = std::from_chars (field.data (), end, out);
				return error == std::errc {} && ptr == end;
			};
			ManagedServerPolicy policy;
			if (!number (fields[17], policy.total) || !number (fields[18], policy.perOrigin)
				|| !number (fields[19], policy.window) || !policy.window || policy.window > 86400
				|| !number (fields[20], policy.originBan) || policy.originBan > 86400
				|| !number (fields[21], policy.totalBan) || policy.totalBan > 86400) return {};
			if (!http && policy != ManagedServerPolicy {}) return {};
			if (text == "-") return policy;
			if (text.size () > 640) return {};
			std::array<std::string_view, 10> keys {};
			for (;;)
			{
				const auto comma = text.find (',');
				const auto pair = text.substr (0, comma);
				const auto equals = pair.find ('=');
				if (policy.records.size () >= keys.size () || pair.size () > 255 ||
					!equals || equals == pair.npos || equals + 1 == pair.size ()) return {};
				const auto key = pair.substr (0, equals);
				const auto value = pair.substr (equals + 1);
				if (key.find_first_not_of (label) != key.npos ||
					value.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:-")
						!= value.npos) return {};
				for (auto prior : keys) if (prior == key) return {};
				std::string lower (key);
				for (auto & ch : lower)
					if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch + ('a' - 'A'));
				if (lower.starts_with ("i2cp.") || lower.starts_with ("sam.")) return {};
				for (auto reserved : { "password", "secret", "token", "privatekey", "passphrase", "credential", "apikey" })
					if (lower.find (reserved) != lower.npos) return {};
				keys[policy.records.size ()] = key;
				policy.records.emplace_back (pair);
				if (comma == text.npos) return policy;
				text.remove_prefix (comma + 1);
			}
		}
	};
}
#endif
