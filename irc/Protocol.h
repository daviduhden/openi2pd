/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: IRC wire grammar for filtered client tunnels.
 */

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace openi2pd::irc
{
// The native ircclient tunnel counts tags against the RFC 2812 line limit.
inline constexpr std::size_t MaxLine = 510, MaxTags = 256, MaxParameters = 15;
inline constexpr std::size_t MaxNick = 32, MaxChannel = 50;
// Incoming direct frames are bounded by the complete IRC line budget; the
// sender prefix and target reduce the practical payload. Outgoing fragments
// still use the smaller 256-byte budget in irc/Otr.cpp.
inline constexpr std::size_t MaxFrame = MaxLine;

enum class CaseMap { Ascii, Strict, Rfc1459 };

/// ASCII-only comparisons are independent of the UI locale.
std::string Fold (std::string_view value, CaseMap mapping = CaseMap::Ascii);
bool Equal (std::string_view left, std::string_view right, CaseMap mapping);
std::string_view TakeWord (std::string_view & input);
bool IsDestination (std::string_view value);
bool IsNick (std::string_view value);
bool IsPrivatePeer (std::string_view nick);
bool IsChannel (std::string_view value);
bool IsModeString (std::string_view value);
bool IsText (std::string_view value);
bool IsChatText (std::string_view value);
/// Reject ambiguous commands and credential operands before rendering,
/// completing or submitting an operator's line. Never retain the input.
bool ReservedInput (std::string_view line);
bool IsFrame (std::string_view value);

/// All views borrow one complete line, excluding CRLF. Consume them
/// synchronously before reusing the input buffer. Tags never confer trust.
struct Message
{
	std::string_view source, time, account;
	std::string verb;
	std::array<std::string_view, MaxParameters> parameters { };
	std::size_t count = 0;
	bool action = false;

	std::string_view Sender () const { return source.substr (0, source.find_first_of ("!@")); }
	std::string_view Last () const { return count ? parameters[count - 1] : std::string_view { }; }
};

/// Parse RFC 2812 section 2.3.1 and the IRCv3 tag prefix. Only an
/// entire, single CTCP ACTION may contain a CTCP delimiter.
std::optional<Message> Parse (std::string_view line);
}
