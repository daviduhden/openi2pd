/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Shared text policy for local, forwarded and administrative logs.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "TextScalar.h"

namespace i2p::log::text
{
	inline constexpr std::string_view Redacted = "<redacted>";
	inline constexpr std::string_view Truncated = "...[truncated]";
	inline constexpr std::size_t MaxFields = 64;
	inline constexpr std::size_t MaxInput = 8192;

	namespace detail
	{
		inline bool EqualKey (std::string_view input, std::string_view key) noexcept
		{
			if (input.size () < key.size ()) return false;
			for (std::size_t i = 0; i < key.size (); ++i)
			{
				const char ch = input[i];
				if ((ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch) != key[i]) return false;
			}
			return true;
		}

		inline bool Boundary (char ch) noexcept
		{
			return !(ch >= '0' && ch <= '9') && !(ch >= 'a' && ch <= 'z') && !(ch >= 'A' && ch <= 'Z');
		}

		inline bool Unsafe (std::uint32_t ch, bool keepTab) noexcept
		{
			return i2p::utf8::IsUnsafeControl (ch, keepTab) || ch == 0x061C || ch == 0x200E || ch == 0x200F
				|| (ch >= 0x2028 && ch <= 0x202E) || (ch >= 0x2066 && ch <= 0x2069) || ch == 0xFEFF;
		}

		// An escape can quote a separator even without surrounding
		// quotes. A compound or unterminated value owns the entire tail.
		inline std::size_t FieldEnd (std::string_view input, std::size_t first) noexcept
		{
			if (first >= input.size ()) return input.size ();
			const char quote = input[first];
			if (quote == '{' || quote == '[') return input.size ();
			bool quoted = quote == '"' || quote == '\'';
			for (std::size_t i = first + (quoted ? 1 : 0); i < input.size (); ++i)
			{
				if (input[i] == '\\' && i + 1 < input.size ()) ++i;
				else if (quoted)
					quoted = input[i] != quote;
				else if (std::string_view (" \t\r\n,;}])").find (input[i]) != input.npos)
					return i;
			}
			return input.size ();
		}

		// Every control that Flatten turns into a space must also be
		// recognized next to a separator before inspecting the value.
		inline void SkipSpace (std::string_view input, std::size_t & pos) noexcept
		{
			while (pos < input.size ())
			{
				const auto scalar = i2p::utf8::DecodeUtf8Scalar (input, pos);
				const auto ch = scalar.codePoint;
				if (scalar.valid && ch != ' ' && !Unsafe (ch, false) && ch != 0x00A0 && ch != 0x1680
					&& !(ch >= 0x2000 && ch <= 0x200A) && ch != 0x202F && ch != 0x205F && ch != 0x3000)
					break;
				pos += scalar.length;
			}
		}
	}

	// Bound both the input walk and marker expansion. Authorization
	// and Cookie can include several parameters, so suppress the tail.
	inline std::string Redact (std::string_view input, std::size_t limit = MaxFields)
	{
		static constexpr std::string_view fields[] = { "password", "passwd", "privatekey", "private key",
			"private_key", "private-key", "passphrase", "psk", "token", "accesstoken", "refreshtoken",
			"secret", "apikey", "api_key", "api-key", "authorization", "cookie" };
		if (!limit) return { };
		limit = (std::min) (limit, MaxFields);
		// A second pass at an IPC boundary must preserve a marker
		// attached directly to a previously redacted field.
		const bool clipped = input.size () > MaxInput || input.ends_with (Truncated);
		input = input.substr (0, MaxInput);
		if (input.ends_with (Truncated)) input.remove_suffix (Truncated.size ());
		std::string out;
		out.reserve (input.size ());
		for (std::size_t pos = 0; pos < input.size ();)
		{
			const auto before = pos;
			if (!pos || detail::Boundary (input[pos - 1]))
			{
				for (const auto key : fields)
				{
					if (!detail::EqualKey (input.substr (pos), key)) continue;
					auto value = pos + key.size ();
					// A quoted prefixed key can end in "_token" or "-Cookie".
					if (value < input.size () && (input[value] == '"' || input[value] == '\'')) ++value;
					detail::SkipSpace (input, value);
					if (value == input.size () || (input[value] != '=' && input[value] != ':')) continue;
					++value;
					detail::SkipSpace (input, value);
					out.append (input.substr (pos, value - pos));
					out.append (Redacted);
					if (key == "authorization" || key == "cookie")
					{
						if (clipped) out.append (Truncated);
						return out;
					}
					pos = detail::FieldEnd (input, value);
					if (!--limit && pos < input.size ())
					{
						out.append (Truncated);
						return out;
					}
					break;
				}
			}
			if (pos == before) out.push_back (input[pos++]);
		}
		if (clipped) out.append (Truncated);
		return out;
	}

	// The output must be a single UTF-8 line. Never copy a partial
	// sequence or let a bidi override hide part of a diagnostic.
	inline std::string Flatten (std::string_view input, std::size_t budget, bool keepTab,
		std::string_view marker = { })
	{
		std::string out;
		out.reserve ((std::min) (input.size (), budget));
		std::size_t pos = 0;
		while (pos < input.size () && pos < budget)
		{
			const auto scalar = i2p::utf8::DecodeUtf8Scalar (input, pos);
			if (scalar.length > budget - pos) break;
			const auto ch = scalar.codePoint;
			if (!scalar.valid)
				out.push_back ('?');
			else if (detail::Unsafe (ch, keepTab))
				out.push_back (' ');
			else
				out.append (input.substr (pos, scalar.length));
			pos += scalar.length;
		}
		if (pos < input.size () && !marker.empty ())
		{
			// Only reserve space for the ASCII marker on a real cut.
			marker = marker.substr (0, budget);
			auto end = budget - marker.size ();
			if (end < out.size ())
			{
				while (end && (static_cast<unsigned char> (out[end]) & 0xC0) == 0x80) --end;
				out.resize (end);
			}
			out.append (marker);
		}
		return out;
	}
}
