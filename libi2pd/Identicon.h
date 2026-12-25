/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: deterministic Identicon and RandomArt renderers.
 *
 * Pure native implementations derived from the I2P Java 2.14.1
 * imagegen application. The headers expose only pure functions over
 * caller-owned spans and plain values: no I/O, logging, sockets,
 * storage, RNG, clock, image library, HTML or web-serving dependency.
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

#ifndef IDENTICON_H__
#define IDENTICON_H__

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace i2p::identicon
{
	inline constexpr int32_t IDENTICON_MIN_SIZE = 16;
	inline constexpr int32_t IDENTICON_MAX_SIZE = 512;
	inline constexpr int32_t IDENTICON_DEFAULT_SIZE = 32;
	inline constexpr size_t IDENTICON_PATCH_COUNT = 16;
	inline constexpr size_t IDENTICON_MAX_PATCH_VERTICES = 7;
	inline constexpr uint8_t IDENTICON_PATCH_SYMMETRIC = 0x01;
	inline constexpr uint8_t IDENTICON_PATCH_INVERTED = 0x02;
	inline constexpr int32_t IDENTICON_STROKE_DISTANCE_THRESHOLD = 32;
	inline constexpr size_t IDENTICON_MAX_SVG_BYTES = 16 * 1024;

	inline constexpr size_t RANDOMART_FIELD_WIDTH = 17;
	inline constexpr size_t RANDOMART_FIELD_HEIGHT = 9;
	inline constexpr size_t RANDOMART_MAX_DIGEST_BYTES = 64;
	inline constexpr size_t RANDOMART_MAX_KEY_TYPE_BYTES = 16;
	inline constexpr size_t RANDOMART_MAX_PREFIX_BYTES = 32;
	inline constexpr size_t RANDOMART_MAX_OUTPUT_BYTES = 4096;
	inline constexpr std::string_view RANDOMART_DEFAULT_KEY_TYPE = "SHA";
	inline constexpr int32_t RANDOMART_DEFAULT_KEY_SIZE = 256;

	/// 24-bit RGB value used by the identicon renderer.
	struct IdenticonColor
	{
		uint8_t red = 0;
		uint8_t green = 0;
		uint8_t blue = 0;

		friend constexpr bool operator== (const IdenticonColor &, const IdenticonColor &) = default;
	};

	/// One fixed 5x5-grid patch polygon from the Java reference.
	struct IdenticonPatchDefinition
	{
		/// Grid vertex numbers (row-major 0..24), unused entries zero.
		std::array<uint8_t, IDENTICON_MAX_PATCH_VERTICES> vertices { };
		uint8_t vertexCount = 0;
		/// Bit 0: symmetric hint; bit 1: inverted foreground rule.
		uint8_t flags = 0;
	};

	/// One of the nine blocks in a descriptor.
	struct IdenticonPatch
	{
		/// Patch definition index 0..15.
		uint8_t type = 0;
		/// Clockwise quarter-turns 0..3 around the block center.
		uint8_t rotation = 0;
		/// Effective inversion after applying the patch inverted flag.
		bool invert = false;
	};

	/// Complete patch description for a 32-bit identicon code.
	struct IdenticonDescriptor
	{
		int32_t code = 0;
		/// Requested size clamped to IDENTICON_MIN_SIZE..IDENTICON_MAX_SIZE.
		int32_t size = IDENTICON_DEFAULT_SIZE;
		IdenticonColor foreground { };
		IdenticonColor background { 255, 255, 255 };
		bool hasStroke = false;
		/// Complementary outline color; meaningful only when hasStroke.
		IdenticonColor stroke { };
		/// Row-major 3x3 blocks; rows top to bottom, columns left to right.
		std::array<std::array<IdenticonPatch, 3>, 3> patches { };
	};

	/// Block-local polygon vertex in quarter-block grid units 0..4.
	struct IdenticonGridPoint
	{
		uint8_t x = 0;
		uint8_t y = 0;

		friend constexpr bool operator== (const IdenticonGridPoint &, const IdenticonGridPoint &) = default;
	};

	/// Resolved, rotated block geometry for native Canvas-style drawing.
	struct IdenticonPatchGeometry
	{
		uint8_t type = 0;
		uint8_t rotation = 0;
		bool invert = false;
		bool stroked = false;
		uint8_t vertexCount = 0;
		std::array<IdenticonGridPoint, IDENTICON_MAX_PATCH_VERTICES> vertices { };
	};

	/// Java Arrays.hashCode(byte[]) with signed-byte promotion and
	/// 32-bit wraparound.
	int32_t JavaArraysHashCode (std::span<const uint8_t> bytes) noexcept;

	/// Clamp a requested identicon edge size to 16..512.
	constexpr int32_t ClampIdenticonSize (int32_t size) noexcept
	{
		return size < IDENTICON_MIN_SIZE
			? IDENTICON_MIN_SIZE
			: (size > IDENTICON_MAX_SIZE ? IDENTICON_MAX_SIZE : size);
	}

	/// True when the RGB distance is below the Java 32-unit threshold.
	/// Squaring avoids floating-point differences for integer channels.
	constexpr bool NeedsIdenticonStroke (IdenticonColor foreground, IdenticonColor background) noexcept
	{
		const int32_t dr = static_cast<int32_t> (foreground.red) - static_cast<int32_t> (background.red);
		const int32_t dg = static_cast<int32_t> (foreground.green) - static_cast<int32_t> (background.green);
		const int32_t db = static_cast<int32_t> (foreground.blue) - static_cast<int32_t> (background.blue);
		constexpr int32_t threshold = IDENTICON_STROKE_DISTANCE_THRESHOLD;
		return dr * dr + dg * dg + db * db < threshold * threshold;
	}

	/// RGB channel complement (255 - channel).
	constexpr IdenticonColor ComplementaryIdenticonColor (IdenticonColor color) noexcept
	{
		return IdenticonColor { static_cast<uint8_t> (255 - color.red),
			static_cast<uint8_t> (255 - color.green), static_cast<uint8_t> (255 - color.blue) };
	}

	/// Return the fixed 16-entry patch table. Entry 15 is inverted
	/// patch 0.
	std::span<const IdenticonPatchDefinition, IDENTICON_PATCH_COUNT> GetIdenticonPatchDefinitions () noexcept;

	/// Decode a 32-bit code into its clamped size, colors, stroke and 3x3
	/// patch layout. Any code value is valid.
	IdenticonDescriptor DescribeIdenticon (int32_t code, int32_t size) noexcept;

	/// Resolve one descriptor block to rotated quarter-block grid points.
	/// Returns no value for an out-of-range row/column or invalid patch.
	std::optional<IdenticonPatchGeometry> DescribeIdenticonPatch (const IdenticonDescriptor & descriptor,
		size_t row, size_t column) noexcept;

	/// Render a deterministic UTF-8 SVG document (LF lines, <=16 KiB,
	/// no scripts/links/external resources) from a validated descriptor.
	/// Returns no value for an invalid descriptor or exceeded output cap.
	std::optional<std::string> RenderIdenticonSvg (const IdenticonDescriptor & descriptor);

	/// Render an SVG document for a code and clamped size (16..512).
	std::optional<std::string> RenderIdenticonSvg (int32_t code, int32_t size);

	/// Render plain-text GnuTLS-style RandomArt matching Java's non-HTML
	/// mode: a 17x9 field, ASCII or Unicode augmentation/box glyphs, SHA
	/// and 256 defaults, LF line endings and no HTML color markup.
	/// Rejects digests over 64 bytes, key types over 16 printable ASCII
	/// bytes, prefixes over 32 printable ASCII bytes and output over
	/// 4096 bytes.
	std::optional<std::string> RenderRandomArt (std::span<const uint8_t> digest,
		std::string_view keyType = RANDOMART_DEFAULT_KEY_TYPE,
		int32_t keySize = RANDOMART_DEFAULT_KEY_SIZE, bool unicode = false,
		std::string_view prefix = { });
}

#endif
