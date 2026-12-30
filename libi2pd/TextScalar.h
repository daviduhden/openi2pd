/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Shared decoding for length-delimited UTF-8 at text boundaries.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace i2p::utf8
{
	struct Utf8Scalar
	{
		std::uint32_t codePoint = 0;
		std::size_t length = 1;
		bool valid = false;
	};

	// Strict UTF-8 scalar decoder. Overlong forms, surrogates,
	// values above U+10FFFF, stray continuations and truncated tails
	// are invalid and consume one byte so callers make progress.
	inline Utf8Scalar DecodeUtf8Scalar (std::string_view text, std::size_t offset) noexcept
	{
		Utf8Scalar scalar;
		if (offset >= text.size ()) return scalar;
		const auto lead = static_cast<unsigned char> (text[offset]);
		if (lead < 0x80)
		{
			scalar.codePoint = lead;
			scalar.valid = true;
			return scalar;
		}
		std::size_t extra = 0;
		std::uint32_t value = 0;
		unsigned char secondMinimum = 0x80;
		unsigned char secondMaximum = 0xBF;
		if (lead >= 0xC2 && lead <= 0xDF)
		{
			extra = 1;
			value = lead & 0x1F;
		}
		else if (lead >= 0xE0 && lead <= 0xEF)
		{
			extra = 2;
			value = lead & 0x0F;
			if (lead == 0xE0)
				secondMinimum = 0xA0;
			else if (lead == 0xED)
				secondMaximum = 0x9F;
		}
		else if (lead >= 0xF0 && lead <= 0xF4)
		{
			extra = 3;
			value = lead & 0x07;
			if (lead == 0xF0)
				secondMinimum = 0x90;
			else if (lead == 0xF4)
				secondMaximum = 0x8F;
		}
		else
			return scalar;
		if (extra >= text.size () - offset) return scalar;
		for (std::size_t index = 1; index <= extra; ++index)
		{
			const auto next = static_cast<unsigned char> (text[offset + index]);
			if (index == 1)
			{
				if (next < secondMinimum || next > secondMaximum) return scalar;
			}
			else if ((next & 0xC0) != 0x80)
				return scalar;
			value = (value << 6) | (next & 0x3F);
		}
		scalar.codePoint = value;
		scalar.length = extra + 1;
		scalar.valid = true;
		return scalar;
	}

	inline bool IsUnsafeControl (std::uint32_t codePoint, bool keepTab = false) noexcept
	{
		if (codePoint == '\t') return !keepTab;
		if (codePoint < 0x20) return true;
		if (codePoint == 0x7F) return true;
		return codePoint >= 0x80 && codePoint <= 0x9F;
	}

	inline constexpr bool IsLineSeparator (std::uint32_t codePoint) noexcept
	{
		return codePoint == 0x2028 || codePoint == 0x2029;
	}

	/// Formatting that can conceal or reorder text in a displayed identifier.
	/// Use only where a caller needs an unambiguous single-line label.
	inline constexpr bool IsDirectionalOrFormatControl (std::uint32_t codePoint) noexcept
	{
		return codePoint == 0x00AD || codePoint == 0x034F || codePoint == 0x061C || codePoint == 0x180E
			|| (codePoint >= 0x200B && codePoint <= 0x200F)
			|| (codePoint >= 0x202A && codePoint <= 0x202E) || (codePoint >= 0x2060 && codePoint <= 0x2064)
			|| (codePoint >= 0x2066 && codePoint <= 0x206F) || codePoint == 0xFEFF
			|| (codePoint >= 0xFFF9 && codePoint <= 0xFFFB) || codePoint == 0xE0001
			|| (codePoint >= 0xE0020 && codePoint <= 0xE007F);
	}
}
