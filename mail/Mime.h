/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/evp.h>

#include "../tui/TerminalText.h"

namespace i2p::mail
{
	inline constexpr size_t MaxMessage = 256 * 1024;
	inline constexpr size_t MaxHeaderBlock = 16 * 1024;
	inline constexpr size_t MaxHeaderLines = 100;
	inline constexpr size_t MaxHeaderLine = 998;
	inline constexpr size_t MaxHeaderValue = 1024;
	inline constexpr size_t MaxContentType = 127;
	inline constexpr size_t MaxFilename = 128;
	inline constexpr size_t MaxAttachments = 32;
	inline constexpr size_t MaxParts = 32;
	inline constexpr unsigned MaxPartDepth = 4;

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

	/// Display-only attachment descriptor. Never use as a path.
	struct Attachment
	{
		std::string filename, contentType;
		size_t size = 0;
	};

	/// Bounded display header metadata. Input controls are replaced.
	struct Headers
	{
		std::string date, from, to, cc, replyTo, messageId, subject, contentType;

		/// Parse a bounded full message or header-only block.
		static std::optional<Headers> Parse (std::string_view data);
	};

	namespace detail
	{
		inline std::string Lower (std::string_view data)
		{
			std::string out (data);
			for (auto & c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
			return out;
		}

		inline std::string_view Trim (std::string_view data)
		{
			while (data.starts_with (' ') || data.starts_with ('\t')) data.remove_prefix (1);
			while (data.ends_with (' ') || data.ends_with ('\t')) data.remove_suffix (1);
			return data;
		}

		/// Clamp valid UTF-8 at a scalar boundary without splitting a unit.
		inline std::string ClampUtf8 (std::string_view input, size_t limit)
		{
			namespace text = i2p::tui::terminal::text;
			if (input.size () <= limit) return std::string (input);
			std::string result;
			for (size_t offset = 0; offset < input.size ();)
			{
				const auto unit = text::Decode (input, offset);
				if (result.size () + unit.length > limit) break;
				result.append (input.substr (offset, unit.length));
				offset += unit.length;
			}
			return result;
		}

		inline std::optional<std::string> Decode (std::string_view data, std::string_view encoding)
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

		inline std::string SanitizeValue (std::string_view value, size_t limit = MaxHeaderValue)
		{
			return ClampUtf8 (Display (value, false), limit);
		}

		inline std::string SubjectValue (std::string_view data)
		{
			if (data.size () >= 12 && Lower (data.substr (0, 10)) == "=?utf-8?b?" && data.ends_with ("?="))
				if (auto decoded = Decode (data.substr (10, data.size () - 12), "base64"))
					return ClampUtf8 (Display (*decoded, false), MaxHeaderValue);
			return SanitizeValue (data);
		}

		inline std::string MediaType (std::string_view value)
		{
			auto media = Lower (Trim (value.substr (0, value.find (';'))));
			return SanitizeValue (media, MaxContentType);
		}

		/// Extract a bounded parameter value, ignoring quoted escapes.
		inline std::optional<std::string> Parameter (std::string_view value, std::string_view name)
		{
			auto pos = value.find (';');
			while (pos != value.npos)
			{
				++pos;
				const auto end = value.find (';', pos);
				auto param = Trim (value.substr (pos, end == value.npos ? value.npos : end - pos));
				const auto equals = param.find ('=');
				if (equals != param.npos)
				{
					const auto key = Lower (Trim (param.substr (0, equals)));
					if (std::string_view (key) == name)
					{
						auto raw = Trim (param.substr (equals + 1));
						if (raw.size () >= 2 && raw.starts_with ('"') && raw.ends_with ('"'))
							raw = raw.substr (1, raw.size () - 2);
						std::string result;
						for (size_t i = 0; i < raw.size (); ++i)
						{
							if (raw[i] == '\\' && i + 1 < raw.size ()) ++i;
							result += raw[i];
						}
						return result;
					}
				}
				if (end == value.npos) break;
				pos = end;
			}
			return std::nullopt;
		}

		/// Sanitize a filename for display only. Never a path or key.
		inline std::string Filename (std::string_view value)
		{
			auto result = Display (value, false);
			for (auto & c : result)
				if (c == '/' || c == '\\' || c == ':') c = '_';
			return ClampUtf8 (result, MaxFilename);
		}

		struct HeaderBlock
		{
			std::string type, disposition, dispositionRaw, encoding;
			Headers metadata;
			bool hasType = false, hasDisposition = false, hasEncoding = false;
			bool hasDate = false, hasFrom = false, hasTo = false, hasCc = false;
			bool hasReplyTo = false, hasMessageId = false, hasSubject = false;
		};

		/// Shared strict parser for up to 100 header lines of <=998 bytes.
		/// Duplicate Content-* and metadata fields fail closed.
		inline bool ParseHeaderBlock (std::string_view headers, bool metadata, HeaderBlock & out)
		{
			if (headers.size () > MaxHeaderBlock + 2) return false;
			size_t fields = 0;
			while (!headers.empty ())
			{
				if (++fields > MaxHeaderLines) return false;
				std::string line;
				do
				{
					const auto end = headers.find ("\r\n");
					if (end == std::string_view::npos || end > MaxHeaderLine) return false;
					line.append (headers.substr (0, end));
					headers.remove_prefix (end + 2);
				}
				while (headers.starts_with (' ') || headers.starts_with ('\t'));
				const auto colon = line.find (':');
				if (colon == std::string::npos || colon == 0) return false;
				const auto key = Lower (std::string_view (line).substr (0, colon));
				const auto value = Trim (std::string_view (line).substr (colon + 1));
				if (key == "content-type")
				{
					if (out.hasType || value.empty ()) return false;
					out.hasType = true;
					out.type = std::string (value);
					if (metadata) out.metadata.contentType = MediaType (value);
				}
				else if (key == "content-disposition")
				{
					if (out.hasDisposition || value.empty ()) return false;
					out.hasDisposition = true;
					out.dispositionRaw = std::string (value);
					out.disposition = Lower (Trim (value.substr (0, value.find (';'))));
				}
				else if (key == "content-transfer-encoding")
				{
					if (out.hasEncoding || value.empty ()) return false;
					out.hasEncoding = true;
					out.encoding = Lower (value);
				}
				else if (metadata)
				{
					if (key == "date")
					{
						if (out.hasDate) return false;
						out.hasDate = true;
						out.metadata.date = SanitizeValue (value);
					}
					else if (key == "from")
					{
						if (out.hasFrom) return false;
						out.hasFrom = true;
						out.metadata.from = SanitizeValue (value);
					}
					else if (key == "to")
					{
						if (out.hasTo) return false;
						out.hasTo = true;
						out.metadata.to = SanitizeValue (value);
					}
					else if (key == "cc")
					{
						if (out.hasCc) return false;
						out.hasCc = true;
						out.metadata.cc = SanitizeValue (value);
					}
					else if (key == "reply-to")
					{
						if (out.hasReplyTo) return false;
						out.hasReplyTo = true;
						out.metadata.replyTo = SanitizeValue (value);
					}
					else if (key == "message-id")
					{
						if (out.hasMessageId) return false;
						out.hasMessageId = true;
						out.metadata.messageId = SanitizeValue (value);
					}
					else if (key == "subject")
					{
						if (out.hasSubject) return false;
						out.hasSubject = true;
						out.metadata.subject = SubjectValue (value);
					}
				}
			}
			return true;
		}
	}

	inline std::optional<Headers> Headers::Parse (std::string_view data)
	{
		if (data.empty () || data.size () > MaxMessage || data.find ('\0') != data.npos) return {};
		std::string_view headers;
		const auto split = data.find ("\r\n\r\n");
		if (split != data.npos)
		{
			if (split > MaxHeaderBlock) return {};
			headers = data.substr (0, split + 2);
		}
		else
		{
			if (!data.ends_with ("\r\n") || data.size () > MaxHeaderBlock + 2) return {};
			headers = data;
		}
		detail::HeaderBlock block;
		if (!detail::ParseHeaderBlock (headers, true, block)) return {};
		return block.metadata;
	}

	/// A bounded text-only projection of a single POP3 message.
	/// Skip attachments and HTML from the body; expose only bounded
	/// attachment metadata and never fall back to raw MIME.
	struct Message
	{
		std::string from, subject, body;
		Headers headers;
		std::vector<Attachment> attachments;

		static std::optional<Message> Parse (std::string_view data)
		{
			if (data.empty () || data.size () > MaxMessage || data.find ('\0') != data.npos) return {};
			Message result;
			unsigned parts = 0;
			if (!result.Part (data, 0, parts) || result.body.empty ()) return {};
			return result;
		}

	private:
		bool AddAttachment (std::string_view data, const detail::HeaderBlock & fields, std::string_view media)
		{
			if (attachments.size () >= MaxAttachments) return false;
			auto decoded = detail::Decode (data, fields.encoding);
			if (!decoded) return false;
			Attachment item;
			item.contentType = media.empty () ? std::string ("text/plain") : std::string (media);
			if (auto filename = detail::Parameter (fields.dispositionRaw, "filename"); filename)
				item.filename = detail::Filename (*filename);
			else if (auto name = detail::Parameter (fields.type, "name"); name)
				item.filename = detail::Filename (*name);
			item.size = decoded->size ();
			attachments.push_back (std::move (item));
			return true;
		}

		bool Part (std::string_view data, unsigned depth, unsigned & parts)
		{
			if (++parts > MaxParts || depth > MaxPartDepth) return false;
			const auto split = data.find ("\r\n\r\n");
			if (split > MaxHeaderBlock) return false;
			auto rawHeaders = data.substr (0, split + 2);
			data.remove_prefix (split + 4);
			detail::HeaderBlock fields;
			if (!detail::ParseHeaderBlock (rawHeaders, depth == 0, fields)) return false;
			if (depth == 0)
			{
				headers = fields.metadata;
				from = headers.from;
				subject = headers.subject;
			}
			const auto media = detail::MediaType (fields.type);
			const bool attachment = !fields.disposition.empty () && fields.disposition != "inline";
			if (attachment) return AddAttachment (data, fields, media);
			if (media.starts_with ("multipart/")) return Multipart (data, fields.type, depth, parts);
			if (!media.empty () && media != "text/plain") return AddAttachment (data, fields, media);
			if (body.empty ())
			{
				auto decoded = detail::Decode (data, fields.encoding);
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
				auto param = detail::Trim (type.substr (0, type.find (';')));
				auto equals = param.find ('=');
				if (equals == param.npos || detail::Lower (detail::Trim (param.substr (0, equals))) != "boundary") continue;
				auto name = detail::Trim (param.substr (equals + 1));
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
