/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test deterministic Identicon and RandomArt rendering.
 *
 * Pins Java-compatible signed-byte Arrays.hashCode, the fixed
 * NineBlockIdenticonRenderer2 patch table, patch decomposition,
 * rotation/inversion/stroke thresholds, SVG geometry and RandomArt
 * ASCII/Unicode fixtures. The vectors are derived from I2P Java
 * 2.14.1 imagegen; no file, network, timer, RNG or server is used.
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Identicon.h"

namespace
{
using namespace i2p::identicon;

void TestJavaArraysHashCode ()
{
	const std::array<uint8_t, 0> empty { };
	assert (JavaArraysHashCode (empty) == 1);
	const std::array<uint8_t, 1> minusOne { 0xff };
	assert (JavaArraysHashCode (minusOne) == 30);
	const std::array<uint8_t, 1> minus128 { 0x80 };
	assert (JavaArraysHashCode (minus128) == -97);

	const std::array<uint8_t, 4> small { 0, 1, 2, 3 };
	assert (JavaArraysHashCode (small) == 924547);
	const std::array<uint8_t, 4> mixed { 0xff, 0x80, 0x7f, 0x00 };
	assert (JavaArraysHashCode (mixed) == 774659);

	std::array<uint8_t, 32> zeros { };
	std::array<uint8_t, 32> ff;
	ff.fill (0xff);
	std::array<uint8_t, 32> sequence { };
	for (size_t i = 0; i < sequence.size (); ++i) sequence[i] = static_cast<uint8_t> (i);
	std::array<uint8_t, 32> highBytes;
	highBytes.fill (0x80);

	assert (JavaArraysHashCode (zeros) == 2111290369);
	assert (JavaArraysHashCode (ff) == -1824556543);
	assert (JavaArraysHashCode (sequence) == -2052482031);
	assert (JavaArraysHashCode (highBytes) == 834059265);
}

void TestPatchTable ()
{
	const auto definitions = GetIdenticonPatchDefinitions ();
	assert (definitions.size () == 16);

	const std::array<std::array<uint8_t, 7>, 16> expectedVertices { { { 0, 4, 24, 20, 0, 0, 0 },
		{ 0, 4, 20, 0, 0, 0, 0 }, { 2, 24, 20, 0, 0, 0, 0 }, { 0, 2, 20, 22, 0, 0, 0 }, { 2, 14, 22, 10, 0, 0, 0 },
		{ 0, 14, 24, 22, 0, 0, 0 }, { 2, 24, 22, 13, 11, 22, 20 }, { 0, 14, 22, 0, 0, 0, 0 }, { 6, 8, 18, 16, 0, 0, 0 },
		{ 4, 20, 10, 12, 2, 0, 0 }, { 0, 2, 12, 10, 0, 0, 0 }, { 10, 14, 22, 0, 0, 0, 0 }, { 20, 12, 24, 0, 0, 0, 0 },
		{ 10, 2, 12, 0, 0, 0, 0 }, { 0, 2, 10, 0, 0, 0, 0 }, { 0, 4, 24, 20, 0, 0, 0 } } };
	const std::array<uint8_t, 16> expectedCounts { 4, 3, 3, 4, 4, 4, 7, 3, 4, 5, 4, 3, 3, 3, 3, 4 };
	const std::array<uint8_t, 16> expectedFlags { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 3 };
	for (size_t i = 0; i < definitions.size (); ++i)
	{
		assert (definitions[i].vertices == expectedVertices[i]);
		assert (definitions[i].vertexCount == expectedCounts[i]);
		assert (definitions[i].flags == expectedFlags[i]);
	}
	assert (definitions[15].vertices == definitions[0].vertices);
}

void TestDescribeIdenticon ()
{
	const auto zero = DescribeIdenticon (0, 32);
	assert (zero.code == 0);
	assert (zero.size == 32);
	assert ((zero.foreground == IdenticonColor { 0, 0, 0 }));
	assert ((zero.background == IdenticonColor { 255, 255, 255 }));
	assert (!zero.hasStroke);
	assert ((zero.stroke == IdenticonColor { 0, 0, 0 }));

	assert (zero.patches[1][1].type == 0 && zero.patches[1][1].rotation == 0);
	assert (!zero.patches[1][1].invert);
	assert (zero.patches[0][1].type == 0 && zero.patches[0][1].rotation == 0);
	assert (zero.patches[1][2].type == 0 && zero.patches[1][2].rotation == 1);
	assert (zero.patches[2][1].type == 0 && zero.patches[2][1].rotation == 2);
	assert (zero.patches[1][0].type == 0 && zero.patches[1][0].rotation == 3);
	assert (zero.patches[0][0].type == 0 && zero.patches[0][0].rotation == 0);
	assert (zero.patches[0][2].type == 0 && zero.patches[0][2].rotation == 1);
	assert (zero.patches[2][2].type == 0 && zero.patches[2][2].rotation == 2);
	assert (zero.patches[2][0].type == 0 && zero.patches[2][0].rotation == 3);

	const auto negative = DescribeIdenticon (-2034984870, 64);
	assert (negative.code == -2034984870);
	assert (negative.size == 64);
	assert ((negative.foreground == IdenticonColor { 128, 168, 160 }));
	assert (!negative.hasStroke);
	assert (negative.patches[1][1].type == 8 && negative.patches[1][1].rotation == 0);
	assert (!negative.patches[1][1].invert);
	assert (negative.patches[0][1].type == 6 && negative.patches[0][1].rotation == 1);
	assert (negative.patches[1][2].type == 6 && negative.patches[1][2].rotation == 2);
	assert (negative.patches[2][1].type == 6 && negative.patches[2][1].rotation == 3);
	assert (negative.patches[1][0].type == 6 && negative.patches[1][0].rotation == 0);
	assert (negative.patches[0][0].type == 11 && negative.patches[0][0].rotation == 0);
	assert (negative.patches[0][2].type == 11 && negative.patches[0][2].rotation == 1);
	assert (negative.patches[2][2].type == 11 && negative.patches[2][2].rotation == 2);
	assert (negative.patches[2][0].type == 11 && negative.patches[2][0].rotation == 3);
	assert (!negative.patches[0][0].invert);

	assert (DescribeIdenticon (1, 32).patches[1][1].type == 4);
	assert (DescribeIdenticon (2, 32).patches[1][1].type == 8);
	const auto middleInverted = DescribeIdenticon (3, 32);
	assert (middleInverted.patches[1][1].type == 15);
	assert (middleInverted.patches[1][1].invert);
	const auto middleToggled = DescribeIdenticon (7, 32);
	assert (middleToggled.patches[1][1].type == 15);
	assert (!middleToggled.patches[1][1].invert);

	const auto inverted = DescribeIdenticon (15480, 32);
	assert (inverted.patches[0][0].type == 15 && inverted.patches[0][0].invert);
	assert (inverted.patches[0][1].type == 15 && inverted.patches[0][1].invert);
	assert (!inverted.patches[1][1].invert);
	const auto toggled = DescribeIdenticon (31992, 32);
	assert (toggled.patches[0][0].type == 15 && !toggled.patches[0][0].invert);
	assert (toggled.patches[0][1].type == 15 && !toggled.patches[0][1].invert);

	assert ((NeedsIdenticonStroke (IdenticonColor { 248, 240, 232 }, IdenticonColor { 255, 255, 255 })));
	assert ((!NeedsIdenticonStroke (IdenticonColor { 248, 224, 248 }, IdenticonColor { 255, 255, 255 })));
	const auto stroked = DescribeIdenticon (-69402624, 32);
	assert ((stroked.foreground == IdenticonColor { 248, 240, 232 }));
	assert (stroked.hasStroke);
	assert ((stroked.stroke == IdenticonColor { 7, 15, 23 }));
	assert (ComplementaryIdenticonColor (stroked.foreground) == stroked.stroke);
	const auto unstroked = DescribeIdenticon (-73465856, 32);
	assert ((unstroked.foreground == IdenticonColor { 248, 224, 248 }));
	assert (!unstroked.hasStroke);

	assert (ClampIdenticonSize (0) == 16);
	assert (ClampIdenticonSize (15) == 16);
	assert (ClampIdenticonSize (16) == 16);
	assert (ClampIdenticonSize (512) == 512);
	assert (ClampIdenticonSize (513) == 512);
	assert (ClampIdenticonSize (100000) == 512);
	assert (DescribeIdenticon (0, 0).size == 16);
	assert (DescribeIdenticon (0, -5).size == 16);
	assert (DescribeIdenticon (0, 100000).size == 512);
}

void TestPatchGeometry ()
{
	const auto zero = DescribeIdenticon (0, 32);
	assert (!DescribeIdenticonPatch (zero, 3, 0));
	assert (!DescribeIdenticonPatch (zero, 0, 3));

	const auto rotated = DescribeIdenticon (34816, 32);
	const auto top = DescribeIdenticonPatch (rotated, 0, 1);
	assert (top && top->type == 2 && top->rotation == 1 && !top->invert && !top->stroked);
	assert (top->vertexCount == 3);
	assert ((top->vertices[0] == IdenticonGridPoint { 4, 2 }));
	assert ((top->vertices[1] == IdenticonGridPoint { 0, 4 }));
	assert ((top->vertices[2] == IdenticonGridPoint { 0, 0 }));

	const auto right = DescribeIdenticonPatch (rotated, 1, 2);
	assert (right && right->rotation == 2 && right->vertexCount == 3);
	assert ((right->vertices[0] == IdenticonGridPoint { 2, 4 }));
	assert ((right->vertices[1] == IdenticonGridPoint { 0, 0 }));
	assert ((right->vertices[2] == IdenticonGridPoint { 4, 0 }));

	const auto bottom = DescribeIdenticonPatch (rotated, 2, 1);
	assert (bottom && bottom->rotation == 3 && bottom->vertexCount == 3);
	assert ((bottom->vertices[0] == IdenticonGridPoint { 0, 2 }));
	assert ((bottom->vertices[1] == IdenticonGridPoint { 4, 0 }));
	assert ((bottom->vertices[2] == IdenticonGridPoint { 4, 4 }));

	const auto left = DescribeIdenticonPatch (rotated, 1, 0);
	assert (left && left->rotation == 0 && left->vertexCount == 3);
	assert ((left->vertices[0] == IdenticonGridPoint { 2, 0 }));
	assert ((left->vertices[1] == IdenticonGridPoint { 4, 4 }));
	assert ((left->vertices[2] == IdenticonGridPoint { 0, 4 }));

	const auto corner = DescribeIdenticonPatch (rotated, 0, 2);
	assert (corner && corner->type == 0 && corner->rotation == 1 && corner->vertexCount == 4);
	assert ((corner->vertices[0] == IdenticonGridPoint { 4, 0 }));
	assert ((corner->vertices[1] == IdenticonGridPoint { 4, 4 }));
	assert ((corner->vertices[2] == IdenticonGridPoint { 0, 4 }));
	assert ((corner->vertices[3] == IdenticonGridPoint { 0, 0 }));

	IdenticonDescriptor custom;
	custom.size = 32;
	custom.patches[0][0] = IdenticonPatch { 6, 0, false };
	const auto multi = DescribeIdenticonPatch (custom, 0, 0);
	assert (multi && multi->vertexCount == 7);
	assert ((multi->vertices[0] == IdenticonGridPoint { 2, 0 }));
	assert ((multi->vertices[1] == IdenticonGridPoint { 4, 4 }));
	assert ((multi->vertices[2] == IdenticonGridPoint { 2, 4 }));
	assert ((multi->vertices[3] == IdenticonGridPoint { 3, 2 }));
	assert ((multi->vertices[4] == IdenticonGridPoint { 1, 2 }));
	assert ((multi->vertices[5] == IdenticonGridPoint { 2, 4 }));
	assert ((multi->vertices[6] == IdenticonGridPoint { 0, 4 }));

	const auto inverted = DescribeIdenticon (15480, 32);
	const auto invertedGeometry = DescribeIdenticonPatch (inverted, 0, 0);
	assert (invertedGeometry && invertedGeometry->invert);

	custom.patches[0][0] = IdenticonPatch { 16, 0, false };
	assert (!DescribeIdenticonPatch (custom, 0, 0));
	custom.patches[0][0] = IdenticonPatch { 0, 4, false };
	assert (!DescribeIdenticonPatch (custom, 0, 0));
}

void TestSvg ()
{
	const std::string expected =
		R"IDENTICON_SVG(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 60 60">
<rect width="60" height="60" fill="#ffffff"/>
<rect x="0" y="0" width="20" height="20" fill="#ffffff"/>
<polygon points="0,0 20,0 20,20 0,20" fill="#000000"/>
<rect x="20" y="0" width="20" height="20" fill="#ffffff"/>
<polygon points="20,0 40,0 40,20 20,20" fill="#000000"/>
<rect x="40" y="0" width="20" height="20" fill="#ffffff"/>
<polygon points="60,0 60,20 40,20 40,0" fill="#000000"/>
<rect x="0" y="20" width="20" height="20" fill="#ffffff"/>
<polygon points="0,40 0,20 20,20 20,40" fill="#000000"/>
<rect x="20" y="20" width="20" height="20" fill="#ffffff"/>
<polygon points="20,20 40,20 40,40 20,40" fill="#000000"/>
<rect x="40" y="20" width="20" height="20" fill="#ffffff"/>
<polygon points="60,20 60,40 40,40 40,20" fill="#000000"/>
<rect x="0" y="40" width="20" height="20" fill="#ffffff"/>
<polygon points="0,60 0,40 20,40 20,60" fill="#000000"/>
<rect x="20" y="40" width="20" height="20" fill="#ffffff"/>
<polygon points="40,60 20,60 20,40 40,40" fill="#000000"/>
<rect x="40" y="40" width="20" height="20" fill="#ffffff"/>
<polygon points="60,60 40,60 40,40 60,40" fill="#000000"/>
</svg>
)IDENTICON_SVG";
	assert (expected.size () == 1190);

	const auto rendered = RenderIdenticonSvg (0, 32);
	assert (rendered && *rendered == expected);
	const auto repeated = RenderIdenticonSvg (0, 32);
	assert (repeated && *repeated == expected);
	assert (RenderIdenticonSvg (DescribeIdenticon (0, 32)) == rendered);

	const auto clampedLow = RenderIdenticonSvg (0, 0);
	const auto expectedLow = RenderIdenticonSvg (0, 16);
	assert (clampedLow && expectedLow && *clampedLow == *expectedLow);
	assert (clampedLow->find ("width=\"16\" height=\"16\"") != std::string::npos);
	const auto clampedHigh = RenderIdenticonSvg (0, 100000);
	const auto expectedHigh = RenderIdenticonSvg (0, 512);
	assert (clampedHigh && expectedHigh && *clampedHigh == *expectedHigh);
	assert (clampedHigh->find ("width=\"512\" height=\"512\"") != std::string::npos);

	const auto stroked = RenderIdenticonSvg (-69402624, 64);
	assert (stroked && stroked->size () == 1988);
	assert (stroked->size () <= IDENTICON_MAX_SVG_BYTES);
	assert (stroked->find ("fill=\"#f8f0e8\"") != std::string::npos);
	assert (stroked->find ("stroke=\"#070f17\" stroke-width=\"1\"") != std::string::npos);
	assert (stroked->find ("<polygon points=") != std::string::npos);
	assert (stroked->ends_with ("</svg>\n"));
	for (char ch : *stroked)
	{
		assert (ch != '\r');
		assert (static_cast<unsigned char> (ch) <= 0x7f);
	}
	for (const char * forbidden : { "<script", "<image", "href", "url(", "onload", "<html", "<style" })
		assert (stroked->find (forbidden) == std::string::npos);

	IdenticonDescriptor invalid;
	invalid.size = 32;
	invalid.patches[0][0] = IdenticonPatch { 16, 0, false };
	assert (!RenderIdenticonSvg (invalid));
	invalid.patches[0][0] = IdenticonPatch { 0, 4, false };
	assert (!RenderIdenticonSvg (invalid));
	invalid.patches[0][0] = IdenticonPatch { 0, 0, false };
	invalid.size = 15;
	assert (!RenderIdenticonSvg (invalid));
	invalid.size = 32;
	const auto allPatches = RenderIdenticonSvg (invalid);
	assert (allPatches && allPatches->size () <= IDENTICON_MAX_SVG_BYTES);
}

void TestRandomArt ()
{
	std::array<uint8_t, 32> sequence { };
	for (size_t i = 0; i < sequence.size (); ++i) sequence[i] = static_cast<uint8_t> (i);

	const std::string expectedAscii = "+--[ SHA  256]----+\n"
									  "|^^O@@E.          |\n"
									  "|@@O++..          |\n"
									  "|o+.. ..          |\n"
									  "|       .         |\n"
									  "|        S        |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "+-----------------+\n";
	const std::string expectedUnicode
		= "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80[ SHA  "
		  "256]\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x90\n"
		  "\xE2\x94\x82\xE2\x98\x8D\xE2\x98\x8D\xE2\x98\x86\xE2\x98\x88\xE2\x98\x88\xE2\x98\x8F\xE2\x98\x80          "
		  "\xE2\x94\x82\n"
		  "\xE2\x94\x82\xE2\x98\x88\xE2\x98\x88\xE2\x98\x86\xE2\x98\x82\xE2\x98\x82\xE2\x98\x80\xE2\x98\x80          "
		  "\xE2\x94\x82\n"
		  "\xE2\x94\x82\xE2\x98\x81\xE2\x98\x82\xE2\x98\x80\xE2\x98\x80 \xE2\x98\x80\xE2\x98\x80          "
		  "\xE2\x94\x82\n"
		  "\xE2\x94\x82       \xE2\x98\x80         \xE2\x94\x82\n"
		  "\xE2\x94\x82        \xE2\x98\x8E        \xE2\x94\x82\n"
		  "\xE2\x94\x82                 \xE2\x94\x82\n"
		  "\xE2\x94\x82                 \xE2\x94\x82\n"
		  "\xE2\x94\x82                 \xE2\x94\x82\n"
		  "\xE2\x94\x82                 \xE2\x94\x82\n"
		  "\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80"
		  "\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80"
		  "\xE2\x94\x98\n";
	assert (expectedAscii.size () == 220);
	assert (expectedUnicode.size () > expectedAscii.size ());

	const auto ascii = RenderRandomArt (sequence);
	assert (ascii && *ascii == expectedAscii);
	const auto explicitAscii = RenderRandomArt (sequence, "SHA", 256, false, { });
	assert (explicitAscii && *explicitAscii == expectedAscii);
	const auto unicode = RenderRandomArt (sequence, "SHA", 256, true, { });
	assert (unicode && *unicode == expectedUnicode);
	assert (unicode->find ("<") == std::string::npos);
	assert (unicode->find ("font") == std::string::npos);
	assert (unicode->find ("<pre") == std::string::npos);

	std::array<uint8_t, 32> zeros { };
	const std::string expectedZero = "+--[ SHA  256]----+\n"
									 "|E....            |\n"
									 "|     .           |\n"
									 "|      .          |\n"
									 "|       .         |\n"
									 "|        S        |\n"
									 "|                 |\n"
									 "|                 |\n"
									 "|                 |\n"
									 "|                 |\n"
									 "+-----------------+\n";
	const auto zeroArt = RenderRandomArt (zeros);
	assert (zeroArt && *zeroArt == expectedZero);

	const std::array<uint8_t, 0> emptyDigest { };
	const std::string expectedEmpty = "+--[ SHA  256]----+\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|        E        |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "|                 |\n"
									  "+-----------------+\n";
	const auto emptyArt = RenderRandomArt (emptyDigest);
	assert (emptyArt && *emptyArt == expectedEmpty);

	std::array<uint8_t, 64> digest64 { };
	for (size_t i = 0; i < digest64.size (); ++i) digest64[i] = static_cast<uint8_t> ((i * 37) & 0xff);
	const std::string expected64 = "+--[ SHA  256]----+\n"
								   "| .oo=**+         |\n"
								   "|o.++BXOoo        |\n"
								   "|.=.*X&oo..       |\n"
								   "|o ==/=o+=        |\n"
								   "| o.#B#*=S.       |\n"
								   "|  .+^X&o         |\n"
								   "|  o=.#E+         |\n"
								   "|  .oo =.         |\n"
								   "|     ...         |\n"
								   "+-----------------+\n";
	const auto art64 = RenderRandomArt (digest64);
	assert (art64 && *art64 == expected64);

	const std::array<uint8_t, 4> small { 1, 2, 3, 4 };
	const std::string expectedPrefix = "> +--[XYZAB]---+\n"
									   "> |Eoo.. .          |\n"
									   "> |   . . .         |\n"
									   "> |        .        |\n"
									   "> |         .       |\n"
									   "> |        S        |\n"
									   "> |                 |\n"
									   "> |                 |\n"
									   "> |                 |\n"
									   "> |                 |\n"
									   "> +-----------------+\n";
	const auto prefixed = RenderRandomArt (small, "XYZAB", 0, false, "> ");
	assert (prefixed && *prefixed == expectedPrefix);
	const auto noSize = RenderRandomArt (small, "XYZAB", -1, false, "> ");
	assert (noSize && *noSize == expectedPrefix);

	const std::string expectedKey16Header = "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80[ABCDEFGHIJKLMNOP  384]\xE2\x94\x90\n";
	const auto key16 = RenderRandomArt (small, "ABCDEFGHIJKLMNOP", 384, true, { });
	assert (key16 && key16->starts_with (expectedKey16Header));
	assert (key16->size () <= RANDOMART_MAX_OUTPUT_BYTES);

	for (const auto * art : { &expectedAscii, &expectedZero, &expectedEmpty, &expected64, &expectedPrefix })
	{
		assert (art->find ('\r') == std::string::npos);
		size_t lines = 0;
		for (char ch : *art)
			if (ch == '\n') ++lines;
		assert (lines == 11);
	}
	for (const char * forbidden : { "<html", "<font", "<pre", "<span", "</span>" })
		assert (expectedAscii.find (forbidden) == std::string::npos);

	std::array<uint8_t, 65> digest65 { };
	assert (!RenderRandomArt (digest65));
	assert (RenderRandomArt (std::span<const uint8_t> (digest64.data (), 64)));

	assert (RenderRandomArt (small, std::string (16, 'A')).has_value ());
	assert (!RenderRandomArt (small, std::string (17, 'A')));
	assert (!RenderRandomArt (small, "SHA\n"));
	assert (!RenderRandomArt (small, std::string ("A\x7f", 2)));
	assert (!RenderRandomArt (small, std::string ("A\x80", 2)));

	const std::string prefix32 (32, '>');
	assert (RenderRandomArt (small, "SHA", 256, false, prefix32).has_value ());
	assert (!RenderRandomArt (small, "SHA", 256, false, std::string (33, '>')));
	assert (!RenderRandomArt (small, "SHA", 256, false, ">\n"));

	const auto maximum = RenderRandomArt (digest64, "ABCDEFGHIJKLMNOP", 1000000, true, prefix32);
	assert (maximum && maximum->size () <= RANDOMART_MAX_OUTPUT_BYTES);
	assert (maximum->starts_with (prefix32));
	assert (maximum->find ('\r') == std::string::npos);
}
}

int main ()
{
	static_assert (IDENTICON_MIN_SIZE == 16);
	static_assert (IDENTICON_MAX_SIZE == 512);
	static_assert (IDENTICON_DEFAULT_SIZE == 32);
	static_assert (RANDOMART_FIELD_WIDTH == 17);
	static_assert (RANDOMART_FIELD_HEIGHT == 9);
	static_assert (RANDOMART_MAX_DIGEST_BYTES == 64);
	static_assert (RANDOMART_MAX_KEY_TYPE_BYTES == 16);
	static_assert (RANDOMART_MAX_OUTPUT_BYTES == 4096);
	static_assert (ClampIdenticonSize (0) == 16);
	static_assert (ClampIdenticonSize (512) == 512);

	TestJavaArraysHashCode ();
	TestPatchTable ();
	TestDescribeIdenticon ();
	TestPatchGeometry ();
	TestSvg ();
	TestRandomArt ();
	return 0;
}
