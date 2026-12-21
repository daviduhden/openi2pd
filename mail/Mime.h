/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <openssl/evp.h>

#include "../tui/TerminalText.h"

namespace i2p::mail
{
	inline constexpr size_t MaxMessage = 256 * 1024;

	/// Return display-only UTF-8. Never interpret HTML or follow URLs.
	inline std::string Display (std::string_view input, bool multiline)
	{
		namespace text = i2p::tui::terminal::text;
		std::string result;
		for (size_t offset = 0; offset < input.size ();)
		{
			const auto unit = text::Decode (input, offset);
			offset += unit.length;
			auto c = unit.codePoint;
			if (multiline && c == '\r') continue;
			if (multiline && c == '\n') result += '\n';
			else if (c < 32 || (c >= 127 && c <= 159) || c == 0x061c ||
				(c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
				(c >= 0x2060 && c <= 0x206f) || c == 0xfeff) result += ' ';
			else result += text::Encode (c);
		}
		return result;
	}

	/// A bounded text-only projection of a single POP3 message.
	/// Skip attachments and HTML. Never fall back to raw MIME.
	struct Message
	{
		std::string from, subject, body;

		static std::optional<Message> Parse (std::string_view data)
		{
			if (data.empty () || data.size () > MaxMessage || data.find ('\0') != data.npos) return {};
			Message result;
			unsigned parts = 0;
			if (!result.Part (data, 0, parts) || result.body.empty ()) return {};
			return result;
		}

	private:
		static std::string Lower (std::string_view data)
		{
			std::string out (data);
			for (auto & c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
			return out;
		}

		static std::string_view Trim (std::string_view data)
		{
			while (data.starts_with (' ') || data.starts_with ('\t')) data.remove_prefix (1);
			while (data.ends_with (' ') || data.ends_with ('\t')) data.remove_suffix (1);
			return data;
		}

		static std::optional<std::string> Decode (std::string_view data, std::string_view encoding)
		{
			if (encoding.empty () || encoding == "7bit" || encoding == "8bit") return std::string (data);
			std::string result;
			if (encoding == "base64")
			{
				std::string compact;
				for (auto c : data) if (c != '\r' && c != '\n' && c != ' ' && c != '\t') compact += c;
				if (compact.empty () || compact.size () % 4) return {};
				auto pad = compact.ends_with ("==") ? 2u : compact.ends_with ('=') ? 1u : 0u;
				if (compact.find ('=') < compact.size () - pad) return {};
				result.resize (compact.size ());
				auto size = EVP_DecodeBlock (reinterpret_cast<unsigned char *> (result.data ()),
					reinterpret_cast<const unsigned char *> (compact.data ()), static_cast<int> (compact.size ()));
				if (size < 0 || static_cast<size_t> (size) != compact.size () / 4 * 3) return {};
				result.resize (static_cast<size_t> (size) - pad);
				return result;
			}
			if (encoding != "quoted-printable") return {};
			while (!data.empty ())
			{
				auto c = data.front ();
				data.remove_prefix (1);
				if (c != '=') result += c;
				else if (data.starts_with ("\r\n")) data.remove_prefix (2);
				else
				{
					if (data.size () < 2) return {};
					unsigned byte = 0;
					auto parsed = std::from_chars (data.data (), data.data () + 2, byte, 16);
					if (parsed.ec != std::errc {} || parsed.ptr != data.data () + 2) return {};
					result += static_cast<char> (byte);
					data.remove_prefix (2);
				}
			}
			return result;
		}

		static std::string Subject (std::string_view data)
		{
			if (data.size () >= 12 && Lower (data.substr (0, 10)) == "=?utf-8?b?" && data.ends_with ("?="))
				if (auto decoded = Decode (data.substr (10, data.size () - 12), "base64"))
					return Display (*decoded, false);
			return Display (data, false);
		}

		bool Part (std::string_view data, unsigned depth, unsigned & parts)
		{
			if (++parts > 32 || depth > 4) return false;
			const auto split = data.find ("\r\n\r\n");
			if (split > 16384) return false;
			auto headers = data.substr (0, split + 2);
			data.remove_prefix (split + 4);
			std::string type, disposition, encoding;
			size_t fields = 0;
			while (!headers.empty ())
			{
				if (++fields > 100) return false;
				std::string line;
				do
				{
					auto end = headers.find ("\r\n");
					if (end > 998) return false;
					line.append (headers.substr (0, end));
					headers.remove_prefix (end + 2);
				}
				while (headers.starts_with (' ') || headers.starts_with ('\t'));
				auto colon = line.find (':');
				if (!colon || colon == line.npos) return false;
				auto key = Lower (std::string_view (line).substr (0, colon));
				auto value = Trim (std::string_view (line).substr (colon + 1));
				if (!depth && key == "from") from = Display (value, false);
				if (!depth && key == "subject") subject = Subject (value);
				if (key == "content-type")
				{
					if (!type.empty () || value.empty ()) return false;
					type = value;
				}
				if (key == "content-disposition")
				{
					if (!disposition.empty () || value.empty ()) return false;
					disposition = Lower (Trim (value.substr (0, value.find (';'))));
				}
				if (key == "content-transfer-encoding")
				{
					if (!encoding.empty () || value.empty ()) return false;
					encoding = Lower (value);
				}
			}
			if (!disposition.empty () && disposition != "inline") return true;
			auto media = Lower (Trim (std::string_view (type).substr (0, type.find (';'))));
			if (media.starts_with ("multipart/")) return Multipart (data, type, depth, parts);
			if (!media.empty () && media != "text/plain") return true;
			if (body.empty ())
			{
				auto decoded = Decode (data, encoding);
				if (!decoded) return false;
				body = Display (*decoded, true);
			}
			return true;
		}

		bool Multipart (std::string_view data, std::string_view type, unsigned depth, unsigned & parts)
		{
			std::string boundary;
			while (true)
			{
				const auto next = type.find (';');
				if (next == type.npos) break;
				type.remove_prefix (next + 1);
				auto param = Trim (type.substr (0, type.find (';')));
				auto equals = param.find ('=');
				if (equals == param.npos || Lower (Trim (param.substr (0, equals))) != "boundary") continue;
				auto name = Trim (param.substr (equals + 1));
				if (name.size () >= 2 && name.starts_with ('"') && name.ends_with ('"'))
					name = name.substr (1, name.size () - 2);
				if (!boundary.empty () || name.empty () || name.size () > 70) return false;
				boundary = "--";
				boundary += name;
			}
			if (boundary.empty ()) return false;
			const auto finish = boundary + "--";
			std::optional<std::string_view> current;
			while (!data.empty ())
			{
				auto end = data.find ("\r\n");
				auto line = data.substr (0, end);
				if (line == boundary || line == finish)
				{
					if (current)
					{
						const auto count = current->size () - data.size ();
						if (count < 2 || !Part (current->substr (0, count - 2), depth + 1, parts)) return false;
					}
					if (line == finish) return current.has_value ();
					data.remove_prefix (line.size ());
					if (data.empty ()) return false;
					data.remove_prefix (2);
					current = data;
					continue;
				}
				if (end == data.npos) return false;
				data.remove_prefix (end + 2);
			}
			return false;
		}
	};
}
