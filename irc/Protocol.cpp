/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: IRC line parsing and destination policy.
 */

#include "Protocol.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <system_error>
#include "../libi2pd/ApplicationRoute.h"
#include "../tui/TerminalText.h"

namespace openi2pd::irc
{
namespace
{
constexpr std::string_view Letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
constexpr std::string_view Digits = "0123456789";

char FoldChar (char c, CaseMap mapping)
{
	if (c >= 'A' && c <= 'Z') return static_cast<char> (c + ('a' - 'A'));
	if (mapping != CaseMap::Ascii)
	{
		if (c == '[') return '{';
		if (c == ']') return '}';
		if (c == '\\') return '|';
		if (c == '~' && mapping == CaseMap::Rfc1459) return '^';
	}
	return c;
}

void SkipSpaces (std::string_view & input)
{
	while (input.starts_with (' ')) input.remove_prefix (1);
}

// A pasted Unicode space can look like the IRC separator. Recognize it
// for refusal only, without modifying a wire parameter or chat body.
std::size_t InputSpace (std::string_view text)
{
	if (text.empty ()) return 0;
	const auto unit = i2p::tui::terminal::text::Decode (text, 0);
	const auto c = unit.codePoint;
	return c == ' ' || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A)
		|| c == 0x202F || c == 0x205F || c == 0x3000 ? unit.length : 0;
}

bool Credential (std::string_view text)
{
	for (;;)
	{
		while (const auto size = InputSpace (text)) text.remove_prefix (size);
		if (!text.starts_with (':') && !text.starts_with ('/')) break;
		text.remove_prefix (1);
	}
	// Compare borrowed words. A first word can be the entire message.
	for (const auto word : { "identify", "register", "pass", "password", "authenticate", "oper", "login",
		"auth", "nickserv", "chanserv" })
	{
		const std::string_view keyword = word;
		if (Equal (text.substr (0, keyword.size ()), keyword, CaseMap::Ascii)
			&& (text.size () == keyword.size () || InputSpace (text.substr (keyword.size ())))) return true;
	}
	return false;
}

bool Timestamp (std::string_view value)
{
	// IRCv3 server-time is UTC with millisecond precision. Do not
	// interpret a peer's timestamp as a local deadline or ordering key.
	constexpr std::string_view format = "0000-00-00T00:00:00.000Z";
	if (value.size () != format.size ()) return false;
	for (std::size_t i = 0; i < format.size (); ++i)
		if (format[i] == '0' ? Digits.find (value[i]) == Digits.npos : value[i] != format[i]) return false;
	auto pair = [value] (std::size_t offset)
		{ return static_cast<unsigned int> (10 * (value[offset] - '0') + (value[offset + 1] - '0')); };
	const auto year = std::chrono::year (static_cast<int> (100 * pair (0) + pair (2)));
	const auto date = year / std::chrono::month (pair (5)) / std::chrono::day (pair (8));
	const auto hour = pair (11), minute = pair (14), second = pair (17);
	if (!date.ok () || hour > 23 || minute > 59) return false;
	// IRCv3 permits a leap second at the end of a UTC day.
	return second < 60 || (second == 60 && hour == 23 && minute == 59);
}

bool Tags (std::string_view tags, Message & message)
{
	if (tags.empty () || tags.size () > MaxTags || tags.ends_with (';') || !IsText (tags)) return false;
	while (!tags.empty ())
	{
		const auto end = tags.find (';');
		const auto pair = tags.substr (0, end);
		const auto sep = pair.find ('=');
		if (!sep || pair.empty ()) return false;
		const auto key = pair.substr (0, sep);
		const auto value = sep == pair.npos ? std::string_view { } : pair.substr (sep + 1);
		// Only consume the two restricted, unescaped formats we use.
		// Unknown tags and client-only tags are inert. Last value wins.
		if (key == "time") message.time = Timestamp (value) ? value : std::string_view { };
		// A backslash is valid in a nickname but escapes the next
		// character in a tag. Do not display the encoded spelling.
		if (key == "account")
			message.account = value.find ('\\') == value.npos && IsNick (value) ? value : std::string_view { };
		if (end == tags.npos) break;
		tags.remove_prefix (end + 1);
	}
	return true;
}
}

std::string Fold (std::string_view value, CaseMap mapping)
{
	std::string result (value);
	for (auto & c : result) c = FoldChar (c, mapping);
	return result;
}

bool Equal (std::string_view left, std::string_view right, CaseMap mapping)
{
	if (left.size () != right.size ()) return false;
	for (std::size_t i = 0; i < left.size (); ++i)
		if (FoldChar (left[i], mapping) != FoldChar (right[i], mapping)) return false;
	return true;
}

std::string_view TakeWord (std::string_view & input)
{
	SkipSpaces (input);
	const auto word = input.substr (0, input.find (' '));
	input.remove_prefix (word.size ());
	SkipSpaces (input);
	return word;
}

bool IsDestination (std::string_view value)
{
	return i2p::app::ValidDestination (value);
}

bool IsNick (std::string_view value)
{
	if (value.empty () || value.size () > MaxNick || Digits.find (value.front ()) != Digits.npos || value.starts_with ('-'))
		return false;
	constexpr std::string_view special = "[]\\\x60_^{}|~-";
	return std::ranges::all_of (value, [=] (char c)
		{ return Letters.find (c) != Letters.npos || Digits.find (c) != Digits.npos || special.find (c) != special.npos; });
}

bool IsPrivatePeer (std::string_view nick)
{
	if (!IsNick (nick)) return false;
	const auto name = Fold (nick);
	return !name.ends_with ("serv") && name != "ns" && name != "cs" && name != "os" && name != "hs"
		&& name != "ms" && name != "bs" && name != "q" && name != "x";
}

bool IsChannel (std::string_view value)
{
	return value.size () >= 2 && value.size () <= MaxChannel
		&& (value.starts_with ('#') || value.starts_with ('&') || value.starts_with ('+') || value.starts_with ('!'))
		&& value.find_first_of (" ,:") == value.npos && IsText (value);
}

bool IsModeString (std::string_view value)
{
	return value.size () >= 2 && (value.front () == '+' || value.front () == '-')
		&& std::ranges::all_of (value.substr (1), [] (char c) { return Letters.find (c) != Letters.npos; });
}

bool IsText (std::string_view value)
{
	namespace text = i2p::tui::terminal::text;
	for (std::size_t offset = 0; offset < value.size ();)
	{
		const auto unit = text::Decode (value, offset);
		if ((unit.length == 1 && unit.codePoint == text::REPLACEMENT_CHARACTER)
			|| text::DisplayCodePoint (unit.codePoint) != unit.codePoint)
			return false;
		offset += unit.length;
	}
	return true;
}

bool IsChatText (std::string_view value)
{
	if (value.empty () || value.size () > MaxLine || !IsText (value) || value.find ("?OTR") != value.npos)
		return false;
	while (!value.empty () && (value.front () == ' ' || value.front () == ':')) value.remove_prefix (1);
	const auto first = TakeWord (value);
	return !first.empty () && !Equal (first, "dcc", CaseMap::Ascii) && !Equal (first, "xdcc", CaseMap::Ascii);
}

bool ReservedInput (std::string_view line)
{
	if (line.size () > MaxLine || Credential (line)) return true;
	if (!line.starts_with ('/'))
	{
		// An indented /msg or /otr is never ordinary channel text.
		while (const auto size = InputSpace (line)) line.remove_prefix (size);
		return line.starts_with ('/');
	}
	line.remove_prefix (1);
	const auto command = TakeWord (line);
	const auto is = [command] (std::string_view word) { return Equal (command, word, CaseMap::Ascii); };
	if (is ("msg") || is ("notice"))
	{
		const auto target = TakeWord (line);
		return (!IsPrivatePeer (target) && !IsChannel (target) && (IsNick (target) || !line.empty ()))
			|| Credential (line);
	}
	if (is ("me") || is ("away")) return Credential (line);
	if (is ("join"))
	{
		TakeWord (line);
		return !line.empty (); // A second operand would be a channel key.
	}
	if (is ("mode") || is ("topic"))
	{
		auto rest = line;
		const auto first = TakeWord (rest);
		// A mode string also starts with '+' or '-' and can look like a
		// server-advertised channel prefix. Keep it in the mode position.
		if (IsChannel (first) && !IsModeString (first)) line = rest;
		if (is ("topic")) return Credential (line);
		return TakeWord (line).find ('k') != std::string_view::npos;
	}
	return is ("ns") || is ("cs") || is ("os") || is ("hs") || is ("ms") || is ("bs")
		|| is ("raw") || is ("quote");
}

bool IsFrame (std::string_view value)
{
	if (!value.starts_with ("?OTR") || value.size () <= 4 || value.size () > MaxFrame) return false;
	value.remove_prefix (4);
	// The provider validates protocol contents. Do not let it inject
	// visible text, CTCP, an IRC command, or unsolicited query prose.
	if (value.starts_with ('v') && value.ends_with ('?'))
		return value.size () > 2 && value.substr (1, value.size () - 2).find_first_not_of ("23") == value.npos;
	constexpr std::string_view base64 = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/=";
	if (value.starts_with (':') && value.ends_with ('.'))
		return value.size () > 2 && value.substr (1, value.size () - 2).find_first_not_of (base64) == value.npos;
	// OTRv3 section "Fragmentation". Bound the reassembly work before
	// the provider sees an untrusted count, index or instance field.
	auto number = [&] (char separator, unsigned int & out, int radix)
	{
		const auto end = value.find (separator);
		if (end == value.npos || !end || end > (radix == 16 ? 8u : 5u)) return false;
		const auto stop = value.data () + end;
		const auto parsed = std::from_chars (value.data (), stop, out, radix);
		if (parsed.ec != std::errc { } || parsed.ptr != stop) return false;
		value.remove_prefix (end + 1);
		return true;
	};
	if (value.starts_with ('|'))
	{
		value.remove_prefix (1);
		unsigned int instance = 0;
		if (!number ('|', instance, 16) || !number (',', instance, 16)) return false;
	}
	else if (value.starts_with (',')) value.remove_prefix (1);
	else return false;
	unsigned int index = 0, count = 0;
	if (!number (',', index, 10) || !number (',', count, 10) || !index || index > count || count > 64
		|| !value.ends_with (','))
		return false;
	value.remove_suffix (1);
	if (index == 1)
	{
		if (!value.starts_with ("?OTR:")) return false;
		value.remove_prefix (5);
	}
	if (index == count)
	{
		if (!value.ends_with ('.')) return false;
		value.remove_suffix (1);
	}
	return value.find_first_not_of (base64) == value.npos && (!value.empty () || index == count);
}

std::optional<Message> Parse (std::string_view line)
{
	if (line.empty () || line.size () > MaxLine || line.starts_with (' ')) return { };
	Message message;
	if (line.starts_with ('@') && !Tags (TakeWord (line).substr (1), message)) return { };
	if (line.starts_with (':'))
	{
		message.source = TakeWord (line).substr (1);
		if (message.source.empty () || !IsText (message.source)) return { };
	}
	const auto command = TakeWord (line);
	if (command.empty () || command.size () > 32
		|| (command.find_first_not_of (Letters) != command.npos
			&& (command.size () != 3 || command.find_first_not_of (Digits) != command.npos)))
		return { };
	message.verb = Fold (command);
	while (!line.empty ())
	{
		if (message.count == MaxParameters) return { };
		auto & parameter = message.parameters[message.count++];
		if (line.starts_with (':'))
		{
			parameter = line.substr (1);
			line = { };
		}
		else
			parameter = TakeWord (line);
		if (message.verb == "privmsg" && message.count == 2 && parameter.starts_with ("\001ACTION ")
			&& parameter.ends_with ('\001') && parameter.size () > 9)
		{
			message.action = true;
			parameter = parameter.substr (8, parameter.size () - 9);
		}
		if (!IsText (parameter)) return { };
	}
	if (message.action && message.count != 2) return { };
	return message;
}
}
