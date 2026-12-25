/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: deterministic Identicon and RandomArt renderers.
 *
 * Pure native implementations derived from the I2P Java 2.14.1
 * imagegen application.
 *
 * Identicon derivation provenance (I2P Java 2.14.1):
 *   apps/imagegen/identicon/core/src/main/java/com/docuverse/identicon/
 *   NineBlockIdenticonRenderer2.java
 *   apps/imagegen/imagegen/webapp/src/main/java/net/i2p/imagegen/
 *   IdenticonServlet.java
 *
 * (The MIT License)
 *
 * Copyright (c) 2007-2014 Don Park <donpark@docuverse.com>
 * Contributor   2014-2014 Paulo Miguel Almeida Rodenas <paulo.ubuntu@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files
 * (the 'Software'), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * RandomArt derivation provenance (I2P Java 2.14.1):
 *   apps/imagegen/imagegen/webapp/src/main/java/net/i2p/imagegen/
 *   RandomArt.java
 *
 * Translated to Java and modified from:
 * gnutls lib/extras/randomart.c
 *
 * $OpenBSD: key.c,v 1.98 2011/10/18 04:58:26 djm Exp $
 *
 * Copyright (c) 2000, 2001 Markus Friedl.  All rights reserved.
 * Copyright (c) 2008 Alexander von Gernler.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "Identicon.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace i2p::identicon
{
	namespace
	{
		using PatchDefinitions = std::array<IdenticonPatchDefinition, IDENTICON_PATCH_COUNT>;

		constexpr PatchDefinitions PATCH_DEFINITIONS { {
			{ { 0, 4, 24, 20 }, 4, IDENTICON_PATCH_SYMMETRIC },
			{ { 0, 4, 20 }, 3, 0 },
			{ { 2, 24, 20 }, 3, 0 },
			{ { 0, 2, 20, 22 }, 4, 0 },
			{ { 2, 14, 22, 10 }, 4, IDENTICON_PATCH_SYMMETRIC },
			{ { 0, 14, 24, 22 }, 4, 0 },
			{ { 2, 24, 22, 13, 11, 22, 20 }, 7, 0 },
			{ { 0, 14, 22 }, 3, 0 },
			{ { 6, 8, 18, 16 }, 4, IDENTICON_PATCH_SYMMETRIC },
			{ { 4, 20, 10, 12, 2 }, 5, 0 },
			{ { 0, 2, 12, 10 }, 4, 0 },
			{ { 10, 14, 22 }, 3, 0 },
			{ { 20, 12, 24 }, 3, 0 },
			{ { 10, 2, 12 }, 3, 0 },
			{ { 0, 2, 10 }, 3, 0 },
			{ { 0, 4, 24, 20 }, 4, IDENTICON_PATCH_SYMMETRIC | IDENTICON_PATCH_INVERTED }
		} };

		constexpr std::array<uint8_t, 4> CENTER_PATCH_TYPES { 0, 4, 8, 15 };

		IdenticonPatch MakePatch (uint8_t type, uint8_t rotation, bool inverted) noexcept
		{
			const auto & definition = PATCH_DEFINITIONS[type % IDENTICON_PATCH_COUNT];
			const bool effectiveInvert = inverted != ((definition.flags & IDENTICON_PATCH_INVERTED) != 0);
			return IdenticonPatch { type, static_cast<uint8_t> (rotation & 0x03), effectiveInvert };
		}

		void AppendDecimal (std::string & out, int32_t value)
		{
			if (value == 0)
			{
				out.push_back ('0');
				return;
			}
			const bool negative = value < 0;
			uint32_t magnitude = negative
				? 0u - static_cast<uint32_t> (value)
				: static_cast<uint32_t> (value);
			char digits[10] { };
			size_t count = 0;
			while (magnitude != 0)
			{
				digits[count++] = static_cast<char> ('0' + (magnitude % 10));
				magnitude /= 10;
			}
			if (negative) out.push_back ('-');
			while (count > 0) out.push_back (digits[--count]);
		}

		void AppendHexByte (std::string & out, uint8_t value)
		{
			constexpr char HEX_DIGITS[] = "0123456789abcdef";
			out.push_back (HEX_DIGITS[value >> 4]);
			out.push_back (HEX_DIGITS[value & 0x0f]);
		}

		void AppendColor (std::string & out, IdenticonColor color)
		{
			out.push_back ('#');
			AppendHexByte (out, color.red);
			AppendHexByte (out, color.green);
			AppendHexByte (out, color.blue);
		}

		void AppendPolygonPoints (std::string & out, const IdenticonPatchGeometry & geometry,
			int32_t originX, int32_t originY)
		{
			for (uint8_t i = 0; i < geometry.vertexCount; ++i)
			{
				if (i != 0) out.push_back (' ');
				const auto & point = geometry.vertices[i];
				AppendDecimal (out, originX + static_cast<int32_t> (point.x) * 5);
				out.push_back (',');
				AppendDecimal (out, originY + static_cast<int32_t> (point.y) * 5);
			}
		}

		void AppendRandomArtPrefix (std::string & out, std::string_view prefix)
		{
			if (!prefix.empty ()) out.append (prefix);
		}

		void AppendRandomArtCell (std::string & out, size_t index, bool unicode)
		{
			if (!unicode)
			{
				constexpr std::string_view AUGMENTATION = " .o+=*BOX@%&#/^SE";
				out.push_back (AUGMENTATION[index]);
				return;
			}
			if (index == 0)
			{
				out.push_back (' ');
				return;
			}
			// Unicode augmentation maps indices 1..16 to U+2600..U+260F.
			out.push_back ('\xE2');
			out.push_back ('\x98');
			out.push_back (static_cast<char> (0x80 + (index - 1)));
		}

		void AppendRandomArtBoxChar (std::string & out, std::string_view ascii,
			std::string_view unicode, bool useUnicode)
		{
			if (useUnicode) out.append (unicode);
			else out.append (ascii);
		}

		bool IsPrintableAscii (std::string_view text) noexcept
		{
			for (char ch : text)
			{
				const auto value = static_cast<unsigned char> (ch);
				if (value < 0x20 || value > 0x7e) return false;
			}
			return true;
		}

		void AppendRightAligned (std::string & out, std::string_view text, size_t width)
		{
			if (text.size () < width) out.append (width - text.size (), ' ');
			out.append (text);
		}
	}

	std::span<const IdenticonPatchDefinition, IDENTICON_PATCH_COUNT> GetIdenticonPatchDefinitions () noexcept
	{
		return PATCH_DEFINITIONS;
	}

	int32_t JavaArraysHashCode (std::span<const uint8_t> bytes) noexcept
	{
		uint32_t result = 1;
		for (uint8_t byte : bytes)
		{
			const auto signedByte = static_cast<int8_t> (byte);
			result = result * 31u + static_cast<uint32_t> (static_cast<int32_t> (signedByte));
		}
		return static_cast<int32_t> (result);
	}

	IdenticonDescriptor DescribeIdenticon (int32_t code, int32_t size) noexcept
	{
		const auto raw = static_cast<uint32_t> (code);
		const uint8_t middleType = CENTER_PATCH_TYPES[raw & 0x03u];
		const bool middleInvert = ((raw >> 2) & 0x01u) != 0;
		const uint8_t cornerType = static_cast<uint8_t> ((raw >> 3) & 0x0fu);
		const bool cornerInvert = ((raw >> 7) & 0x01u) != 0;
		const uint8_t cornerTurn = static_cast<uint8_t> ((raw >> 8) & 0x03u);
		const uint8_t sideType = static_cast<uint8_t> ((raw >> 10) & 0x0fu);
		const bool sideInvert = ((raw >> 14) & 0x01u) != 0;
		const uint8_t sideTurn = static_cast<uint8_t> ((raw >> 15) & 0x03u);
		const uint8_t blue = static_cast<uint8_t> ((raw >> 16) & 0x1fu);
		const uint8_t green = static_cast<uint8_t> ((raw >> 21) & 0x1fu);
		const uint8_t red = static_cast<uint8_t> ((raw >> 27) & 0x1fu);

		IdenticonDescriptor descriptor;
		descriptor.code = code;
		descriptor.size = ClampIdenticonSize (size);
		descriptor.foreground = IdenticonColor { static_cast<uint8_t> (red << 3),
			static_cast<uint8_t> (green << 3), static_cast<uint8_t> (blue << 3) };
		descriptor.background = IdenticonColor { 255, 255, 255 };
		descriptor.hasStroke = NeedsIdenticonStroke (descriptor.foreground, descriptor.background);
		if (descriptor.hasStroke) descriptor.stroke = ComplementaryIdenticonColor (descriptor.foreground);

		descriptor.patches[1][1] = MakePatch (middleType, 0, middleInvert);
		descriptor.patches[0][1] = MakePatch (sideType, static_cast<uint8_t> (sideTurn + 0), sideInvert);
		descriptor.patches[1][2] = MakePatch (sideType, static_cast<uint8_t> (sideTurn + 1), sideInvert);
		descriptor.patches[2][1] = MakePatch (sideType, static_cast<uint8_t> (sideTurn + 2), sideInvert);
		descriptor.patches[1][0] = MakePatch (sideType, static_cast<uint8_t> (sideTurn + 3), sideInvert);
		descriptor.patches[0][0] = MakePatch (cornerType, static_cast<uint8_t> (cornerTurn + 0), cornerInvert);
		descriptor.patches[0][2] = MakePatch (cornerType, static_cast<uint8_t> (cornerTurn + 1), cornerInvert);
		descriptor.patches[2][2] = MakePatch (cornerType, static_cast<uint8_t> (cornerTurn + 2), cornerInvert);
		descriptor.patches[2][0] = MakePatch (cornerType, static_cast<uint8_t> (cornerTurn + 3), cornerInvert);
		return descriptor;
	}

	std::optional<IdenticonPatchGeometry> DescribeIdenticonPatch (const IdenticonDescriptor & descriptor,
		size_t row, size_t column) noexcept
	{
		if (row >= 3 || column >= 3) return std::nullopt;
		const auto & patch = descriptor.patches[row][column];
		if (patch.type >= IDENTICON_PATCH_COUNT || patch.rotation > 3) return std::nullopt;
		const auto & definition = PATCH_DEFINITIONS[patch.type];
		if (definition.vertexCount > IDENTICON_MAX_PATCH_VERTICES) return std::nullopt;

		IdenticonPatchGeometry geometry;
		geometry.type = patch.type;
		geometry.rotation = patch.rotation;
		geometry.invert = patch.invert;
		geometry.stroked = descriptor.hasStroke;
		geometry.vertexCount = definition.vertexCount;
		for (uint8_t i = 0; i < definition.vertexCount; ++i)
		{
			const uint8_t vertex = definition.vertices[i];
			if (vertex >= 25) return std::nullopt;
			uint8_t x = static_cast<uint8_t> (vertex % 5);
			uint8_t y = static_cast<uint8_t> (vertex / 5);
			for (uint8_t turn = 0; turn < patch.rotation; ++turn)
			{
				const uint8_t nextX = static_cast<uint8_t> (4 - y);
				y = x;
				x = nextX;
			}
			geometry.vertices[i] = IdenticonGridPoint { x, y };
		}
		return geometry;
	}

	std::optional<std::string> RenderIdenticonSvg (const IdenticonDescriptor & descriptor)
	{
		if (descriptor.size < IDENTICON_MIN_SIZE || descriptor.size > IDENTICON_MAX_SIZE)
			return std::nullopt;

		std::string svg;
		svg.reserve (2048);
		svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"";
		AppendDecimal (svg, descriptor.size);
		svg += "\" height=\"";
		AppendDecimal (svg, descriptor.size);
		svg += "\" viewBox=\"0 0 60 60\">\n";
		svg += "<rect width=\"60\" height=\"60\" fill=\"";
		AppendColor (svg, descriptor.background);
		svg += "\"/>\n";

		for (size_t row = 0; row < 3; ++row)
		{
			for (size_t column = 0; column < 3; ++column)
			{
				const auto geometry = DescribeIdenticonPatch (descriptor, row, column);
				if (!geometry) return std::nullopt;
				const int32_t originX = static_cast<int32_t> (column * 20);
				const int32_t originY = static_cast<int32_t> (row * 20);
				const IdenticonColor background = geometry->invert
					? descriptor.foreground
					: descriptor.background;
				const IdenticonColor fill = geometry->invert
					? descriptor.background
					: descriptor.foreground;

				svg += "<rect x=\"";
				AppendDecimal (svg, originX);
				svg += "\" y=\"";
				AppendDecimal (svg, originY);
				svg += "\" width=\"20\" height=\"20\" fill=\"";
				AppendColor (svg, background);
				svg += "\"/>\n";

				if (geometry->stroked)
				{
					svg += "<polygon points=\"";
					AppendPolygonPoints (svg, *geometry, originX, originY);
					svg += "\" fill=\"none\" stroke=\"";
					AppendColor (svg, descriptor.stroke);
					svg += "\" stroke-width=\"1\"/>\n";
				}
				svg += "<polygon points=\"";
				AppendPolygonPoints (svg, *geometry, originX, originY);
				svg += "\" fill=\"";
				AppendColor (svg, fill);
				svg += "\"/>\n";
			}
		}
		svg += "</svg>\n";
		if (svg.size () > IDENTICON_MAX_SVG_BYTES) return std::nullopt;
		return svg;
	}

	std::optional<std::string> RenderIdenticonSvg (int32_t code, int32_t size)
	{
		return RenderIdenticonSvg (DescribeIdenticon (code, size));
	}

	std::optional<std::string> RenderRandomArt (std::span<const uint8_t> digest,
		std::string_view keyType, int32_t keySize, bool unicode, std::string_view prefix)
	{
		if (digest.size () > RANDOMART_MAX_DIGEST_BYTES) return std::nullopt;
		if (keyType.size () > RANDOMART_MAX_KEY_TYPE_BYTES || !IsPrintableAscii (keyType))
			return std::nullopt;
		if (prefix.size () > RANDOMART_MAX_PREFIX_BYTES || !IsPrintableAscii (prefix))
			return std::nullopt;

		constexpr size_t FIELD_BASE = 8;
		static_assert (RANDOMART_FIELD_HEIGHT == FIELD_BASE + 1);
		static_assert (RANDOMART_FIELD_WIDTH == FIELD_BASE * 2 + 1);

		std::array<std::array<uint8_t, RANDOMART_FIELD_WIDTH>, RANDOMART_FIELD_HEIGHT> field { };
		int32_t x = static_cast<int32_t> (RANDOMART_FIELD_WIDTH / 2);
		int32_t y = static_cast<int32_t> (RANDOMART_FIELD_HEIGHT / 2);
		for (uint8_t byte : digest)
		{
			uint8_t input = byte;
			for (int move = 0; move < 4; ++move)
			{
				x += (input & 0x01) != 0 ? 1 : -1;
				y += (input & 0x02) != 0 ? 1 : -1;
				if (x < 0) x = 0;
				else if (x >= static_cast<int32_t> (RANDOMART_FIELD_WIDTH))
					x = static_cast<int32_t> (RANDOMART_FIELD_WIDTH) - 1;
				if (y < 0) y = 0;
				else if (y >= static_cast<int32_t> (RANDOMART_FIELD_HEIGHT))
					y = static_cast<int32_t> (RANDOMART_FIELD_HEIGHT) - 1;
				auto & count = field[static_cast<size_t> (y)][static_cast<size_t> (x)];
				if (count < 14) ++count;
				input >>= 2;
			}
		}
		field[static_cast<size_t> (RANDOMART_FIELD_HEIGHT / 2)][static_cast<size_t> (RANDOMART_FIELD_WIDTH / 2)] = 15;
		field[static_cast<size_t> (y)][static_cast<size_t> (x)] = 16;

		constexpr std::string_view ASCII_TOP = "-";
		constexpr std::string_view ASCII_BOTTOM = "-";
		constexpr std::string_view ASCII_LEFT = "|";
		constexpr std::string_view ASCII_RIGHT = "|";
		constexpr std::string_view ASCII_TL = "+";
		constexpr std::string_view ASCII_TR = "+";
		constexpr std::string_view ASCII_BL = "+";
		constexpr std::string_view ASCII_BR = "+";
		constexpr std::string_view UNICODE_TOP = "\xE2\x94\x80";
		constexpr std::string_view UNICODE_BOTTOM = "\xE2\x94\x80";
		constexpr std::string_view UNICODE_LEFT = "\xE2\x94\x82";
		constexpr std::string_view UNICODE_RIGHT = "\xE2\x94\x82";
		constexpr std::string_view UNICODE_TL = "\xE2\x94\x8C";
		constexpr std::string_view UNICODE_TR = "\xE2\x94\x90";
		constexpr std::string_view UNICODE_BL = "\xE2\x94\x94";
		constexpr std::string_view UNICODE_BR = "\xE2\x94\x98";

		std::string sizeText;
		if (keySize > 0)
		{
			sizeText.push_back (' ');
			std::string digits;
			AppendDecimal (digits, keySize);
			if (digits.size () < 4) sizeText.append (4 - digits.size (), ' ');
			sizeText += digits;
		}

		const size_t keyTypeWidth = keyType.size () > 4 ? keyType.size () : 4;
		size_t topDashes = 0;
		if (RANDOMART_FIELD_WIDTH > keyTypeWidth + 9)
			topDashes = RANDOMART_FIELD_WIDTH - keyTypeWidth - 9;

		std::string output;
		output.reserve (1024);
		AppendRandomArtPrefix (output, prefix);
		AppendRandomArtBoxChar (output, ASCII_TL, UNICODE_TL, unicode);
		AppendRandomArtBoxChar (output, ASCII_TOP, UNICODE_TOP, unicode);
		AppendRandomArtBoxChar (output, ASCII_TOP, UNICODE_TOP, unicode);
		output.push_back ('[');
		AppendRightAligned (output, keyType, 4);
		output.append (sizeText);
		output.push_back (']');
		for (size_t i = 0; i < topDashes; ++i)
			AppendRandomArtBoxChar (output, ASCII_TOP, UNICODE_TOP, unicode);
		AppendRandomArtBoxChar (output, ASCII_TR, UNICODE_TR, unicode);
		output.push_back ('\n');

		for (size_t row = 0; row < RANDOMART_FIELD_HEIGHT; ++row)
		{
			AppendRandomArtPrefix (output, prefix);
			AppendRandomArtBoxChar (output, ASCII_LEFT, UNICODE_LEFT, unicode);
			for (size_t column = 0; column < RANDOMART_FIELD_WIDTH; ++column)
			{
				const size_t rawIndex = field[row][column];
				const size_t index = rawIndex > 16 ? 16 : rawIndex;
				AppendRandomArtCell (output, index, unicode);
			}
			AppendRandomArtBoxChar (output, ASCII_RIGHT, UNICODE_RIGHT, unicode);
			output.push_back ('\n');
		}

		AppendRandomArtPrefix (output, prefix);
		AppendRandomArtBoxChar (output, ASCII_BL, UNICODE_BL, unicode);
		for (size_t i = 0; i < RANDOMART_FIELD_WIDTH; ++i)
			AppendRandomArtBoxChar (output, ASCII_BOTTOM, UNICODE_BOTTOM, unicode);
		AppendRandomArtBoxChar (output, ASCII_BR, UNICODE_BR, unicode);
		output.push_back ('\n');

		if (output.size () > RANDOMART_MAX_OUTPUT_BYTES) return std::nullopt;
		return output;
	}
}
