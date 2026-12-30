/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: whole-field decimal decoding for local protocol and configuration values.
 */

#ifndef OPENI2PD_DECIMAL_H
#define OPENI2PD_DECIMAL_H

#include <charconv>
#include <concepts>
#include <string_view>
#include <system_error>

namespace i2p::util
{
template <typename T>
concept DecimalInteger = std::integral<T> && requires (const char * first, const char * last, T & result) {
	std::from_chars (first, last, result, 10);
};

/// Parse one field without exposing a prefix on failure. The target type
/// selects the range and whether a minus sign is meaningful. This excludes
/// bool, floating-point fields and character types lacking from_chars.
template <DecimalInteger T>
[[nodiscard]] bool ReadDecimal (std::string_view text, T & value) noexcept
{
	if (text.empty ()) return false;
	T parsed { };
	const auto end = text.data () + text.size ();
	const auto [next, error] = std::from_chars (text.data (), end, parsed, 10);
	if (error != std::errc { } || next != end) return false;
	value = parsed;
	return true;
}

/// Serialized revisions and counts have one spelling, including zero.
template <DecimalInteger T>
[[nodiscard]] bool ReadCanonicalDecimal (std::string_view text, T & value) noexcept
{
	if ((text.size () > 1 && text.front () == '0') || text.starts_with ("-0")) return false;
	return ReadDecimal (text, value);
}
}
#endif
