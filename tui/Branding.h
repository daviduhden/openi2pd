/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: terminal brand marks shared by the console and its display
 * tests. Each mark is plain text with no ANSI escapes and mirrors the
 * canonical terminal text assets; those files end with
 * a newline, while the embedded marks omit it because the console splits
 * and counts lines from newline separators itself. The ASCII variants
 * are the deterministic fallback for --ascii and terminals without
 * box-drawing glyphs.
 */
#ifndef OPENI2PD_TUI_BRANDING_H
#define OPENI2PD_TUI_BRANDING_H

#include <string_view>

namespace i2p::tui::branding
{
inline constexpr std::string_view ProductName = "OpenI2Pd";
inline constexpr std::string_view BrandStatement = "Private routing for the I2P network.";

/// Pure 7-bit ASCII, 15 columns by 6 lines including the wordmark;
/// mirrors assets/branding/terminal/ascii-logo.txt without its final
/// newline.
inline constexpr std::string_view AsciiLogo =
	".-------------.\n"
	"|  .-------.  |\n"
	"|  |   o   |  |\n"
	"|  '-------'  |\n"
	"'-------------'\n"
	"   OpenI2Pd";

/// Box-drawing emblem plus wordmark: single-column glyphs, no emoji or
/// ANSI controls, 15 columns by 6 lines; mirrors
/// assets/branding/terminal/unicode-logo.txt without its final newline.
inline constexpr std::string_view UnicodeLogo =
	"╭─────────────╮\n"
	"│  ╭───────╮  │\n"
	"│  │   ●   │  │\n"
	"│  ╰───────╯  │\n"
	"╰─────────────╯\n"
	"   OpenI2Pd";

/// One-line fallbacks; mirror assets/branding/terminal/compact-ascii.txt
/// and compact-unicode.txt without the final newline.
inline constexpr std::string_view CompactAscii = "[o] OpenI2Pd";
inline constexpr std::string_view CompactUnicode = "◆ OpenI2Pd";

inline constexpr std::string_view Logo (bool ascii, bool compact = false) noexcept
{
	return compact ? (ascii ? CompactAscii : CompactUnicode) : (ascii ? AsciiLogo : UnicodeLogo);
}

inline constexpr int LineCount (std::string_view text) noexcept
{
	if (text.empty ()) return 0;
	int count = 1;
	for (const char ch : text)
		if (ch == '\n') ++count;
	return count;
}
}

#endif
