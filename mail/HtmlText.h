/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "../tui/TerminalText.h"

namespace i2p::mail::detail
{
inline std::optional<std::uint32_t> HtmlEntity (std::string_view token)
{
	if (token == "amp") return '&';
	if (token == "lt") return '<';
	if (token == "gt") return '>';
	if (token == "quot") return '"';
	if (token == "apos") return '\'';
	if (token == "nbsp") return ' ';
	if (!token.starts_with ('#')) return { };
	token.remove_prefix (1);
	const bool hex = token.starts_with ('x') || token.starts_with ('X');
	if (hex) token.remove_prefix (1);
	if (token.empty ()) return { };
	std::uint32_t scalar = 0;
	const auto end = token.data () + token.size ();
	const auto parsed = std::from_chars (token.data (), end, scalar, hex ? 16 : 10);
	if (parsed.ec != std::errc { } || parsed.ptr != end || scalar > 0x10ffff
		|| (scalar >= 0xd800 && scalar <= 0xdfff))
		return { };
	return scalar;
}

/// Return a bounded, printable HTTP(S) or mailto link target from an
/// anchor tag. Other schemes, malformed quoting and oversize values
/// are ignored; the URL is display text and is never opened.
inline std::string HtmlHref (std::string_view tag)
{
	size_t pos = 0;
	auto space = [] (char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; };
	auto lower = [] (char c) { return c >= 'A' && c <= 'Z' ? static_cast<char> (c + 32) : c; };
	if (tag.empty () || lower (tag.front ()) != 'a') return { };
	++pos;
	if (pos < tag.size () && !space (tag[pos]) && tag[pos] != '/' && tag[pos] != '>') return { };
	while (pos < tag.size ())
	{
		while (pos < tag.size () && space (tag[pos])) ++pos;
		if (pos >= tag.size () || tag[pos] == '/' || tag[pos] == '>') break;
		const auto start = pos;
		while (pos < tag.size () && tag[pos] != '=' && !space (tag[pos]) && tag[pos] != '/'
			&& tag[pos] != '>') ++pos;
		std::string name;
		for (size_t i = start; i < pos; ++i) name += lower (tag[i]);
		while (pos < tag.size () && space (tag[pos])) ++pos;
		std::string value;
		if (pos < tag.size () && tag[pos] == '=')
		{
			++pos;
			while (pos < tag.size () && space (tag[pos])) ++pos;
			if (pos < tag.size () && (tag[pos] == '"' || tag[pos] == '\''))
			{
				const char quote = tag[pos++];
				const auto begin = pos;
				while (pos < tag.size () && tag[pos] != quote) ++pos;
				if (pos == tag.size ()) return { };
				value.assign (tag.substr (begin, pos - begin));
				++pos;
			}
			else
			{
				const auto begin = pos;
				while (pos < tag.size () && !space (tag[pos]) && tag[pos] != '>') ++pos;
				value.assign (tag.substr (begin, pos - begin));
			}
			while (pos < tag.size () && space (tag[pos])) ++pos;
		}
		if (name != "href") continue;
		if (value.empty () || value.size () > 512) return { };
		for (char c : value)
			if (static_cast<unsigned char> (c) < 0x21 || static_cast<unsigned char> (c) > 0x7e) return { };
		const auto scheme = [&] (std::string_view prefix)
		{
			return value.size () >= prefix.size ()
				&& std::equal (prefix.begin (), prefix.end (), value.begin (),
					[&lower] (char a, char b) { return a == lower (b); });
		};
		if (!scheme ("http://") && !scheme ("https://") && !scheme ("mailto:")) return { };
		return value;
	}
	return { };
}

/// Extract text from a bounded UTF-8 part. Omit all attributes,
/// comments and active content. Never fetch resources, interpret
/// styles or expose markup as a fallback. Safe anchor targets are
/// retained as visible bracketed text. The caller must still sanitize
/// controls after character references have been decoded.
inline std::optional<std::string> HtmlText (std::string_view input)
{
	std::string result;
	std::vector<std::string> suppressed;
	std::vector<std::string> links;
	char separator = 0;
	auto appendLink = [&] (const std::string & href)
	{
		if (href.empty ()) return;
		if (!result.empty () && result.back () != ' ' && result.back () != '\n') result += ' ';
		result += '[';
		result += href;
		result += ']';
	};
	while (!input.empty ())
	{
		if (!suppressed.empty ())
		{
			const auto opening = input.find ('<');
			if (opening == input.npos) return { };
			input.remove_prefix (opening);
			// A less-than operator in raw script or style content
			// cannot begin a visible text node.
			if ((suppressed.back () == "script" || suppressed.back () == "style") && !input.starts_with ("</"))
			{
				input.remove_prefix (1);
				continue;
			}
		}
		if (input.starts_with ("<!--"))
		{
			const auto end = input.find ("-->", 4);
			if (end == input.npos) return { };
			input.remove_prefix (end + 3);
			continue;
		}
		if (input.starts_with ('<'))
		{
			size_t end = 1;
			char quote = 0;
			for (; end < input.size () && end <= 4096; ++end)
			{
				const auto c = input[end];
				if (quote)
				{
					if (c == quote) quote = 0;
				}
				else if (c == '\'' || c == '"')
					quote = c;
				else if (c == '>')
					break;
				else if (c == '<')
					return { };
			}
			if (end == input.size () || end > 4096) return { };
			auto tag = input.substr (1, end - 1);
			input.remove_prefix (end + 1);
			if (tag.starts_with ('!') || tag.starts_with ('?')) continue;
			const bool closing = tag.starts_with ('/');
			if (closing) tag.remove_prefix (1);
			std::string name (tag.substr (0, tag.find_first_of (" \t\n\r\f/")));
			if (name.empty () || name.size () > 64) return { };
			for (auto & c : name)
				if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
			if (closing && !suppressed.empty () && name == suppressed.back ())
				suppressed.pop_back ();
			else if (!closing && (name == "head" || name == "style" || name == "script" || name == "template"
				|| name == "object" || name == "iframe" || name == "svg" || name == "math" || name == "title"
				|| name == "noscript" || name == "textarea"))
			{
				if (suppressed.size () >= 32) return { };
				suppressed.push_back (name);
			}
			else if (!closing && suppressed.empty () && name == "a" && !tag.empty ())
			{
				if (links.size () >= 32) return { };
				links.push_back (HtmlHref (tag));
			}
			else if (closing && suppressed.empty () && name == "a" && !links.empty ())
			{
				appendLink (links.back ());
				links.pop_back ();
			}
			if (suppressed.empty () && (name == "p" || name == "div" || name == "br" || name == "li"
				|| name == "blockquote" || name == "tr" || name == "hr" || name == "pre"
				|| (name.size () == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6')))
				separator = '\n';
			continue;
		}
		const char c = input.front ();
		input.remove_prefix (1);
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
		{
			if (!separator) separator = ' ';
			continue;
		}
		if (separator && !result.empty ()) result += separator;
		separator = 0;
		if (c == '&')
		{
			const auto end = input.substr (0, 12).find (';');
			if (end != input.npos)
				if (const auto entity = HtmlEntity (input.substr (0, end)))
				{
					result += i2p::tui::terminal::text::Encode (*entity);
					input.remove_prefix (end + 1);
					continue;
				}
		}
		result += c;
	}
	if (!suppressed.empty ()) return { };
	return result;
}
}
