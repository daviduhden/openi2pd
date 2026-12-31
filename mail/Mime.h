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
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/crypto.h>
#include <openssl/evp.h>

#include "../libi2pd/Modern.h"
#include "../tui/TerminalText.h"
#include "HtmlText.h"
#include "MailCommon.h"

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
		if (multiline && c == '\n')
			result += '\n';
		else if (text::DisplayCodePoint (c) != c || c == 0x2065)
			result += ' ';
		else
			result += text::Encode (c);
	}
	return result;
}

/// The label is for display only. The message owns opaque binary
/// data. Never print it, launch a viewer or derive a path from it.
struct Attachment
{
	std::string filename, contentType;
	size_t size = 0;
	std::string data;
};

/// Bounded display header metadata. Input controls are replaced.
struct Headers
{
	std::string date, from, to, cc, replyTo, messageId, subject, contentType;

	/// Parse a bounded full message or header-only block.
	static std::optional<Headers> Parse (std::string_view data);
};

/// Unverified suggestions for a locally reviewed draft. Keep only
/// account names extracted from complete original header values.
/// A malformed list disables Reply All without preventing a read.
struct ReplyAddresses
{
	std::string author;
	std::vector<std::string> visible;
	bool complete = true;
};

namespace detail
{
	inline std::string Lower (std::string_view data)
	{
		std::string out (data);
		for (auto & c : out)
			if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
		return out;
	}

	inline std::string_view Trim (std::string_view data)
	{
		while (data.starts_with (' ') || data.starts_with ('\t')) data.remove_prefix (1);
		while (data.ends_with (' ') || data.ends_with ('\t')) data.remove_suffix (1);
		return data;
	}

	/// Clear a sensitive string before releasing its storage.
	inline void WipeString (std::string & value) noexcept
	{
		if (!value.empty ()) OPENSSL_cleanse (value.data (), value.size ());
		value.clear ();
	}

	inline void WipeHeaders (Headers & headers) noexcept
	{
		WipeString (headers.date);
		WipeString (headers.from);
		WipeString (headers.to);
		WipeString (headers.cc);
		WipeString (headers.replyTo);
		WipeString (headers.messageId);
		WipeString (headers.subject);
		WipeString (headers.contentType);
	}

	inline void WipeReply (ReplyAddresses & reply) noexcept
	{
		WipeString (reply.author);
		for (auto & address : reply.visible) WipeString (address);
		reply.visible.clear ();
		reply.complete = true;
	}

	inline void WipeAttachment (Attachment & file) noexcept
	{
		WipeString (file.filename);
		WipeString (file.contentType);
		WipeString (file.data);
		file.size = 0;
	}

	// RFC 2047 section 5 forbids encoded words in an addr-spec.
	// Accept a bare or bracketed mailbox and SusiMail's default
	// sender label only when it repeats the exact local part.
	inline std::string ReplyMailbox (std::string_view field)
	{
		field = Trim (field);
		if (field.size () > MaxHeaderValue) return { };
		std::string_view label;
		if (const auto start = field.find ('<'); start != field.npos)
		{
			if (!field.ends_with ('>') || (start && field[start - 1] != ' ' && field[start - 1] != '\t'))
				return { };
			label = Trim (field.substr (0, start));
			field.remove_prefix (start + 1);
			field.remove_suffix (1);
		}
		constexpr std::string_view domain = "@mail.i2p";
		if (!Lower (field).ends_with (domain)) return { };
		field.remove_suffix (domain.size ());
		if (!Account (field) || (!label.empty () && label != field)) return { };
		return std::string (field);
	}

	// An invalid, clipped or excessive field invalidates the combined
	// list. Never offer the recognizable subset of a malformed list.
	inline void AppendVisible (ReplyAddresses & reply, std::string_view field)
	{
		if (!reply.complete) return;
		if (field.size () <= MaxHeaderValue)
		{
			while (reply.visible.size () < MaxRecipients)
			{
				const auto comma = field.find (',');
				auto account = ReplyMailbox (field.substr (0, comma));
				if (account.empty ()) break;
				reply.visible.push_back (std::move (account));
				if (comma == field.npos) return;
				field.remove_prefix (comma + 1);
			}
		}
		reply.complete = false;
		reply.visible.clear ();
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

	/// Validate compact base64 before decoding. MIME can discard
	/// folding whitespace first. SMTP challenges cannot.
	inline bool CanonicalBase64 (std::string_view data)
	{
		if (data.empty ()) return true;
		if (data.size () % 4) return false;
		const auto pad = data.ends_with ("==") ? 2u : data.ends_with ('=') ? 1u : 0u;
		data.remove_suffix (pad);
		constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		if (data.find_first_not_of (alphabet) != data.npos) return false;
		const auto last = alphabet.find (data.back ());
		return !(pad == 2 && (last & 15)) && !(pad == 1 && (last & 3));
	}

	inline std::optional<std::string> Decode (std::string_view data, std::string_view encoding)
	{
		if (data.size () > MaxMessage) return { };
		if (encoding.empty () || encoding == "7bit" || encoding == "8bit") return std::string (data);
		std::string result;
		auto clear = modern::ScopeExit ([&] { OPENSSL_cleanse (result.data (), result.size ()); });
		if (encoding == "base64")
		{
			std::string compact;
			compact.reserve (data.size ());
			const auto wipe = modern::ScopeExit ([&] { OPENSSL_cleanse (compact.data (), compact.size ()); });
			for (auto c : data)
				if (c != '\r' && c != '\n' && c != ' ' && c != '\t') compact += c;
			if (compact.empty ()) return std::string { };
			if (!CanonicalBase64 (compact)) return { };
			const auto pad = compact.ends_with ("==") ? 2u : compact.ends_with ('=') ? 1u : 0u;
			result.resize (compact.size ());
			auto size = EVP_DecodeBlock (reinterpret_cast<unsigned char *> (result.data ()),
				reinterpret_cast<const unsigned char *> (compact.data ()), static_cast<int> (compact.size ()));
			if (size < 0 || static_cast<size_t> (size) != compact.size () / 4 * 3) return { };
			result.resize (static_cast<size_t> (size) - pad);
			clear.dismiss ();
			return result;
		}
		if (encoding != "quoted-printable") return { };
		result.reserve (data.size ());
		while (!data.empty ())
		{
			auto c = data.front ();
			data.remove_prefix (1);
			if (c != '=')
				result += c;
			else if (data.starts_with ("\r\n"))
				data.remove_prefix (2);
			else
			{
				if (data.size () < 2) return { };
				unsigned byte = 0;
				auto parsed = std::from_chars (data.data (), data.data () + 2, byte, 16);
				if (parsed.ec != std::errc { } || parsed.ptr != data.data () + 2) return { };
				result += static_cast<char> (byte);
				data.remove_prefix (2);
			}
		}
		clear.dismiss ();
		return result;
	}

	inline std::string SanitizeValue (std::string_view value, size_t limit = MaxHeaderValue)
	{
		return ClampUtf8 (Display (value, false), limit);
	}

	/// Decode common text charsets before filtering terminal controls.
	/// Reject malformed scalars and bound conversion expansion.
	inline std::optional<std::string> Utf8 (std::string_view data, std::string_view charset)
	{
		namespace text = i2p::tui::terminal::text;
		if (data.size () > MaxMessage) return { };
		const auto type = Lower (charset);
		if (type == "iso-8859-1")
		{
			std::string converted;
			for (const char c : data)
			{
				const auto scalar = static_cast<unsigned char> (c);
				if ((scalar < 128 ? 1u : 2u) > MaxMessage - converted.size ()) return { };
				converted += text::Encode (scalar);
			}
			return converted;
		}
		if (type == "us-ascii" || type == "ascii")
		{
			for (const char c : data)
				if (static_cast<unsigned char> (c) > 127) return { };
		}
		else if ((!type.empty () && type != "utf-8" && type != "utf8") || !text::IsValidUtf8 (data))
			return { };
		return std::string (data);
	}

	inline std::optional<std::string> EncodedWord (std::string_view word)
	{
		if (word.size () > 75 || word.size () < 9 || !word.starts_with ("=?") || !word.ends_with ("?="))
			return { };
		word.remove_prefix (2);
		word.remove_suffix (2);
		const auto split = word.find ('?');
		if (!split || split == word.npos || split + 3 >= word.size () || word[split + 2] != '?') return { };
		const auto charset = word.substr (0, split);
		const char encoding = word[split + 1];
		auto payload = std::string (word.substr (split + 3));
		if (payload.find ('?') != payload.npos) return { };
		const bool quoted = encoding == 'Q' || encoding == 'q';
		if (quoted)
			std::replace (payload.begin (), payload.end (), '_', ' ');
		else if (encoding != 'B' && encoding != 'b')
			return { };
		auto decoded = Decode (payload, quoted ? "quoted-printable" : "base64");
		if (!decoded) return { };
		return Utf8 (*decoded, charset);
	}

	/// Only collapse whitespace between adjacent RFC 2047 words.
	/// Keep unsupported words as sanitized literal display text.
	inline std::string DisplayWords (std::string_view data)
	{
		std::string result;
		bool encoded = false;
		while (!data.empty ())
		{
			const auto start = data.find_first_not_of (" \t");
			if (start == data.npos) break;
			const auto spaces = data.substr (0, start);
			data.remove_prefix (start);
			const auto word = data.substr (0, data.find_first_of (" \t"));
			const auto decoded = EncodedWord (word);
			if (!encoded || !decoded) result += spaces;
			if (decoded)
				result += *decoded;
			else
				result += word;
			encoded = decoded.has_value ();
			data.remove_prefix (word.size ());
		}
		return SanitizeValue (result);
	}

	inline std::string MediaType (std::string_view value)
	{
		auto media = Lower (Trim (value.substr (0, value.find (';'))));
		const auto slash = media.find ('/');
		if (!slash || slash == media.npos || slash + 1 == media.size () || media.size () > MaxContentType
			|| media.find ('/', slash + 1) != media.npos
			|| media.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789!#$&^_+.-/") != media.npos)
			return { };
		return media;
	}

	using Parameters = std::map<std::string, std::string>;

	inline void WipeParameters (Parameters & params) noexcept
	{
		for (auto & entry : params) WipeString (entry.second);
		params.clear ();
	}

	inline bool ContinuationKey (std::string_view key, std::string_view name)
	{
		const auto star = std::string (name) + "*";
		if (!key.starts_with (star)) return false;
		key.remove_prefix (star.size ());
		if (key.ends_with ('*')) key.remove_suffix (1);
		if (key.empty () || key.size () > 3 || (key.size () > 1 && key.front () == '0')) return false;
		return key.find_first_not_of ("0123456789") == key.npos;
	}

	/// Parse one unfolded MIME field. Delimiters inside quoted
	/// values are literal. A duplicate key is ambiguous.
	inline bool ParseParameters (std::string_view value, Parameters & result, bool strict = false)
	{
		const auto first = value.find (';');
		if (first == value.npos) return true;
		value.remove_prefix (first);
		while (!value.empty ())
		{
			if (value.front () != ';' || result.size () >= 32) return false;
			value = Trim (value.substr (1));
			if (value.empty ()) return !strict;
			const auto split = value.find_first_of ("=;");
			if (split == value.npos || value[split] != '=') return false;
			const auto key = Lower (Trim (value.substr (0, split)));
			constexpr std::string_view keys = "abcdefghijklmnopqrstuvwxyz0123456789-_*.";
			if (key.empty () || key.find_first_not_of (keys) != key.npos)
				return false;
			if ((key.starts_with ("filename*") && key != "filename*"
					&& !ContinuationKey (key, "filename"))
				|| (key.starts_with ("name*") && key != "name*" && !ContinuationKey (key, "name")))
				return false;
			// A second encoding of a boundary or charset could
			// give another reader a different protected entity.
			// Only display labels support RFC 2231 here.
			if (strict && key.find ('*') != key.npos && key != "filename*" && key != "name*"
				&& !ContinuationKey (key, "filename") && !ContinuationKey (key, "name")) return false;
			value = Trim (value.substr (split + 1));
			std::string raw;
			if (value.starts_with ('"'))
			{
				value.remove_prefix (1);
				while (!value.empty () && value.front () != '"')
				{
					if (value.front () == '\\') value.remove_prefix (1);
					if (value.empty ()) return false;
					raw += value.front ();
					value.remove_prefix (1);
				}
				if (value.empty ()) return false;
				value = Trim (value.substr (1));
			}
			else
			{
				const auto token = value.substr (0, value.find (';'));
				raw = Trim (token);
				if (raw.empty () || raw.find ('"') != raw.npos) return false;
				// Strict MIME tokens exclude tspecials. In particular,
				// RFC 3156 requires quotes around the protocol value.
				if (strict && raw.find_first_of ("()<>@,;:\\/[]?= \t") != raw.npos) return false;
				value.remove_prefix (token.size ());
			}
			if (!result.emplace (key, std::move (raw)).second) return false;
		}
		return true;
	}

	inline bool PercentDecode (std::string_view value, std::string & decoded)
	{
		decoded.clear ();
		while (!value.empty ())
		{
			const auto c = value.front ();
			value.remove_prefix (1);
			if (c != '%')
				decoded += c;
			else
			{
				if (value.size () < 2) return false;
				unsigned byte = 0;
				const auto parsed = std::from_chars (value.data (), value.data () + 2, byte, 16);
				if (parsed.ec != std::errc { } || parsed.ptr != value.data () + 2) return false;
				decoded += static_cast<char> (byte);
				value.remove_prefix (2);
			}
		}
		return true;
	}

	/// Decode a single RFC 2231 extended value. Do not treat
	/// percent escapes as filesystem syntax.
	inline std::optional<std::string> ExtendedValue (std::string_view value)
	{
		const auto first = value.find ('\'');
		if (!first || first == value.npos) return { };
		const auto second = value.find ('\'', first + 1);
		if (second == value.npos) return { };
		const auto charset = value.substr (0, first);
		std::string decoded;
		if (!PercentDecode (value.substr (second + 1), decoded)) return { };
		return Utf8 (decoded, charset);
	}

	inline bool HasExtendedParameter (const Parameters & params, std::string_view name)
	{
		const auto star = std::string (name) + "*";
		if (params.contains (star)) return true;
		for (const auto & entry : params)
			if (ContinuationKey (entry.first, name)) return true;
		return false;
	}

	/// Decode one single or continued RFC 2231 display parameter. A
	/// single and a continuation cannot coexist. Continuations are
	/// either all encoded with an initial charset or all literal UTF-8.
	inline bool DecodeExtendedParameter (const Parameters & params, std::string_view name, std::string & out)
	{
		out.clear ();
		const auto star = std::string (name) + "*";
		std::map<unsigned, std::pair<bool, std::string_view>> parts;
		for (const auto & [key, value] : params)
		{
			if (!ContinuationKey (key, name)) continue;
			auto suffix = std::string_view (key).substr (star.size ());
			const bool encoded = suffix.ends_with ('*');
			if (encoded) suffix.remove_suffix (1);
			unsigned index = 0;
			const auto parsed = std::from_chars (suffix.data (), suffix.data () + suffix.size (), index);
			if (parsed.ec != std::errc { } || parsed.ptr != suffix.data () + suffix.size () || index > 31
				|| !parts.emplace (index, std::make_pair (encoded, std::string_view (value))).second)
				return false;
		}
		if (params.contains (star))
		{
			if (!parts.empty ()) return false;
			auto value = ExtendedValue (params.at (star));
			if (!value) return false;
			out = std::move (*value);
			return true;
		}
		if (parts.empty ()) return true;
		if (!parts.contains (0)) return false;
		const bool encoded = parts.begin ()->second.first;
		for (const auto & entry : parts)
			if (entry.second.first != encoded) return false;
		std::string decoded;
		std::string charset = "utf-8";
		for (unsigned expected = 0; expected < parts.size (); ++expected)
		{
			const auto it = parts.find (expected);
			if (it == parts.end ()) return false;
			auto value = it->second.second;
			if (encoded)
			{
				if (expected == 0)
				{
					const auto first = value.find ('\'');
					const auto second = first == value.npos ? value.npos : value.find ('\'', first + 1);
					if (!first || first == value.npos || second == value.npos) return false;
					charset = Lower (value.substr (0, first));
					value.remove_prefix (second + 1);
				}
				std::string piece;
				if (!PercentDecode (value, piece)) return false;
				decoded += piece;
			}
			else
				decoded += value;
		}
		auto converted = Utf8 (decoded, charset);
		if (!converted) return false;
		out = std::move (*converted);
		return true;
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
		std::string type, disposition, encoding;
		Parameters typeParams, dispositionParams;
		Headers metadata;
		bool hasType = false, hasDisposition = false, hasEncoding = false;
		bool hasDate = false, hasFrom = false, hasTo = false, hasCc = false;
		bool hasReplyTo = false, hasMessageId = false, hasSubject = false;

		HeaderBlock () = default;
		HeaderBlock (const HeaderBlock &) = delete;
		HeaderBlock & operator= (const HeaderBlock &) = delete;
		HeaderBlock (HeaderBlock && other) noexcept
			: type (std::move (other.type)), disposition (std::move (other.disposition)),
			  encoding (std::move (other.encoding)), typeParams (std::move (other.typeParams)),
			  dispositionParams (std::move (other.dispositionParams)), metadata (std::move (other.metadata)),
			  hasType (other.hasType), hasDisposition (other.hasDisposition), hasEncoding (other.hasEncoding),
			  hasDate (other.hasDate), hasFrom (other.hasFrom), hasTo (other.hasTo), hasCc (other.hasCc),
			  hasReplyTo (other.hasReplyTo), hasMessageId (other.hasMessageId), hasSubject (other.hasSubject)
		{
			other.Wipe ();
		}
		HeaderBlock & operator= (HeaderBlock && other) noexcept
		{
			if (this != &other)
			{
				Wipe ();
				type = std::move (other.type);
				disposition = std::move (other.disposition);
				encoding = std::move (other.encoding);
				typeParams = std::move (other.typeParams);
				dispositionParams = std::move (other.dispositionParams);
				metadata = std::move (other.metadata);
				hasType = other.hasType;
				hasDisposition = other.hasDisposition;
				hasEncoding = other.hasEncoding;
				hasDate = other.hasDate;
				hasFrom = other.hasFrom;
				hasTo = other.hasTo;
				hasCc = other.hasCc;
				hasReplyTo = other.hasReplyTo;
				hasMessageId = other.hasMessageId;
				hasSubject = other.hasSubject;
				other.Wipe ();
			}
			return *this;
		}
		~HeaderBlock () { Wipe (); }
		void Wipe () noexcept
		{
			WipeString (type);
			WipeString (disposition);
			WipeString (encoding);
			WipeParameters (typeParams);
			WipeParameters (dispositionParams);
			WipeHeaders (metadata);
			hasType = hasDisposition = hasEncoding = false;
			hasDate = hasFrom = hasTo = hasCc = false;
			hasReplyTo = hasMessageId = hasSubject = false;
		}
	};

	/// Shared strict parser for up to 100 header lines of <=998 bytes.
	/// Duplicate Content-* and metadata fields fail closed.
	inline bool ParseHeaderBlock (std::string_view headers, bool metadata, HeaderBlock & out,
		ReplyAddresses * reply = nullptr, bool strict = false)
	{
		if (headers.size () > MaxHeaderBlock + 2) return false;
		size_t lines = 0;
		bool hasVersion = false;
		while (!headers.empty ())
		{
			std::string line;
			const auto clearLine = modern::ScopeExit ([&] { WipeString (line); });
			do
			{
				if (++lines > MaxHeaderLines) return false;
				const auto end = headers.find ("\r\n");
				if (end == std::string_view::npos || end > MaxHeaderLine) return false;
				if (headers.substr (0, end).find_first_of ("\r\n") != headers.npos) return false;
				line.append (headers.substr (0, end));
				headers.remove_prefix (end + 2);
			} while (headers.starts_with (' ') || headers.starts_with ('\t'));
			const auto colon = line.find (':');
			if (colon == std::string::npos || colon == 0) return false;
			const auto key = Lower (std::string_view (line).substr (0, colon));
			for (char c : key)
				if (c < 33 || c > 126) return false;
			const auto value = detail::Trim (std::string_view (line).substr (colon + 1));
			if (key == "content-type")
			{
				if (out.hasType || !ParseParameters (value, out.typeParams, strict)) return false;
				out.hasType = true;
				out.type = detail::MediaType (value);
				if (out.type.empty ()) return false;
				if (metadata) out.metadata.contentType = out.type;
			}
			else if (key == "content-disposition")
			{
				if (out.hasDisposition || !ParseParameters (value, out.dispositionParams, strict)) return false;
				out.hasDisposition = true;
				out.disposition = Lower (Trim (value.substr (0, value.find (';'))));
				if (out.disposition.empty ()) return false;
			}
			else if (key == "content-transfer-encoding")
			{
				if (out.hasEncoding || value.empty ()) return false;
				out.hasEncoding = true;
				out.encoding = Lower (value);
			}
			else if (strict && key == "mime-version")
			{
				if (hasVersion || value != "1.0") return false;
				hasVersion = true;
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
					if (reply && !out.hasReplyTo) reply->author = ReplyMailbox (value);
					out.metadata.from = DisplayWords (value);
				}
				else if (key == "to")
				{
					if (out.hasTo) return false;
					out.hasTo = true;
					if (reply) AppendVisible (*reply, value);
					out.metadata.to = DisplayWords (value);
				}
				else if (key == "cc")
				{
					if (out.hasCc) return false;
					out.hasCc = true;
					if (reply) AppendVisible (*reply, value);
					out.metadata.cc = DisplayWords (value);
				}
				else if (key == "reply-to")
				{
					if (out.hasReplyTo) return false;
					out.hasReplyTo = true;
					if (reply) reply->author = ReplyMailbox (value);
					out.metadata.replyTo = DisplayWords (value);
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
					out.metadata.subject = DisplayWords (value);
				}
			}
		}
		return true;
	}

	/// Pass each borrowed part verbatim, omitting only the CRLF
	/// that introduces its next delimiter (RFC 2046 section 5.1.1).
	template <class Receive>
	bool Multipart (std::string_view data, std::string_view name, Receive receive, bool strict = false)
	{
		constexpr std::string_view allowed = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ'()+_,-./:=? ";
		if (name.empty () || name.size () > 70 || name.ends_with (' ') || name.find_first_not_of (allowed) != name.npos)
			return false;
		const auto boundary = "--" + std::string (name);
		const auto finish = boundary + "--";
		std::optional<std::string_view> current;
		while (!data.empty ())
		{
			const auto end = data.find ("\r\n");
			auto line = data.substr (0, end);
			while (line.ends_with (' ') || line.ends_with ('\t')) line.remove_suffix (1);
			if (line == boundary || line == finish)
			{
				if (current)
				{
					const auto count = current->size () - data.size ();
					if (count < 2 || !receive (current->substr (0, count - 2))) return false;
				}
				if (line == finish)
					return current.has_value () && (!strict || data.find ("\r\n" + boundary) == data.npos);
				if (end == data.npos) return false;
				data.remove_prefix (end + 2);
				current = data;
				continue;
			}
			// A prefix collision can give other readers a different
			// signed part. Reject it in a security multipart.
			if (end == data.npos || (strict && line.starts_with (boundary))) return false;
			data.remove_prefix (end + 2);
		}
		return false;
	}

	inline bool PgpEnvelope (const HeaderBlock & fields)
	{
		const auto & params = fields.typeParams;
		if (!params.contains ("protocol") || !params.contains ("boundary")) return false;
		const auto protocol = Lower (params.at ("protocol"));
		return (fields.type == "multipart/signed" && protocol == "application/pgp-signature")
			|| (fields.type == "multipart/encrypted" && protocol == "application/pgp-encrypted");
	}

	/// The caller owns the wire image for the lifetime of both views.
	inline std::optional<std::array<std::string_view, 2>> SecurityParts (
		std::string_view body, std::string_view boundary)
	{
		std::array<std::string_view, 2> parts;
		size_t count = 0;
		const auto collect = [&] (std::string_view part)
		{
			if (count >= parts.size () || part.empty ()) return false;
			parts[count++] = part;
			return true;
		};
		if (!Multipart (body, boundary, collect, true) || count != parts.size ()) return { };
		return parts;
	}
}

inline std::optional<Headers> Headers::Parse (std::string_view data)
{
	if (data.empty () || data.size () > MaxMessage || data.find ('\0') != data.npos) return { };
	std::string_view headers;
	const auto split = data.find ("\r\n\r\n");
	if (split != data.npos)
	{
		if (split > MaxHeaderBlock) return { };
		headers = data.substr (0, split + 2);
	}
	else
	{
		if (!data.ends_with ("\r\n") || data.size () > MaxHeaderBlock + 2) return { };
		headers = data;
	}
	detail::HeaderBlock block;
	if (!detail::ParseHeaderBlock (headers, true, block)) return { };
	return std::optional<Headers> (std::move (block.metadata));
}

/// A bounded, owning message. Prefer plain text over extracted
/// HTML text regardless of part order. Never render raw MIME or
/// confuse a named inline file with the body.
struct Message
{
	std::string from, subject, body;
	Headers headers;
	ReplyAddresses reply;
	std::vector<Attachment> attachments;
	bool htmlProjection = false;
	bool htmlSeen = false;
	bool textSeen = false;
	// Retain the original bytes of a top-level PGP/MIME envelope.
	// The ordinary projection and all its headers remain unverified.
	std::string protectedMime { };

	enum class Context { Envelope, ProtectedEntity };

	// Move-only: all owned metadata, labels, body, attachment and
	// protected envelope bytes have one cleansing owner, and move
	// assignment dismantles the destination before taking another.
	Message () = default;
	Message (const Message &) = delete;
	Message & operator= (const Message &) = delete;
	Message (Message && other) noexcept
		: from (std::move (other.from)), subject (std::move (other.subject)), body (std::move (other.body)),
		  headers (std::move (other.headers)), reply (std::move (other.reply)),
		  attachments (std::move (other.attachments)), htmlProjection (other.htmlProjection),
		  htmlSeen (other.htmlSeen), textSeen (other.textSeen),
		  protectedMime (std::move (other.protectedMime))
	{
		other.Wipe ();
	}
	Message & operator= (Message && other) noexcept
	{
		if (this != &other)
		{
			Wipe ();
			from = std::move (other.from);
			subject = std::move (other.subject);
			body = std::move (other.body);
			headers = std::move (other.headers);
			reply = std::move (other.reply);
			attachments = std::move (other.attachments);
			htmlProjection = other.htmlProjection;
			htmlSeen = other.htmlSeen;
			textSeen = other.textSeen;
			protectedMime = std::move (other.protectedMime);
			other.Wipe ();
		}
		return *this;
	}
	~Message () { Wipe (); }

	/// Wipe the current body, attachment labels and bytes, and
	/// protected wire image before releasing them. Retain the
	/// envelope metadata.
	void ClearContent () noexcept
	{
		detail::WipeString (body);
		for (auto & file : attachments) detail::WipeAttachment (file);
		attachments.clear ();
		detail::WipeString (protectedMime);
		htmlProjection = false;
	}

	/// Wipe all owned metadata, labels, content and protected wire
	/// bytes before release or reuse. Safe to call repeatedly.
	void Wipe () noexcept
	{
		ClearContent ();
		detail::WipeString (from);
		detail::WipeString (subject);
		detail::WipeHeaders (headers);
		detail::WipeReply (reply);
		htmlProjection = false;
		htmlSeen = false;
		textSeen = false;
	}

	/// Borrow wire data only for this call. Empty input yields an empty
	/// message. Otherwise refuse malformed structure and non-empty input
	/// with no accessible content: an empty plain-text part is valid,
	/// while HTML must project visible text unless another part supplies
	/// the body, attachment or protected envelope.
	static std::optional<Message> Parse (std::string_view data, Context context = Context::Envelope)
	{
		if (data.size () > MaxMessage || data.find ('\0') != data.npos) return { };
		Message result;
		auto clear = modern::ScopeExit ([&] { result.Wipe (); });
		if (data.empty ())
		{
			clear.dismiss ();
			return std::optional<Message> (std::move (result));
		}
		unsigned parts = 0;
		if (!result.Part (data, 0, parts, context)
			|| (result.body.empty () && result.attachments.empty () && result.protectedMime.empty ()
				&& (!result.textSeen || result.htmlSeen)))
			return { };
		clear.dismiss ();
		return std::optional<Message> (std::move (result));
	}

private:
	bool AddAttachment (std::string_view data, const detail::HeaderBlock & fields)
	{
		if (attachments.size () >= MaxAttachments) return false;
		Attachment item;
		const auto clear = modern::ScopeExit ([&] { detail::WipeAttachment (item); });
		item.contentType = fields.type.empty () ? "text/plain" : fields.type;
		const auto & disposition = fields.dispositionParams;
		const auto & type = fields.typeParams;
		if (detail::HasExtendedParameter (disposition, "filename")
			|| (!disposition.contains ("filename") && detail::HasExtendedParameter (type, "name")))
		{
			const bool fromDisposition = detail::HasExtendedParameter (disposition, "filename");
			std::string filename;
			const auto clearFilename = modern::ScopeExit ([&] { detail::WipeString (filename); });
			if (!detail::DecodeExtendedParameter (fromDisposition ? disposition : type,
					fromDisposition ? "filename" : "name", filename))
				return false;
			item.filename = detail::Filename (filename);
		}
		else if (disposition.contains ("filename"))
			item.filename = detail::Filename (disposition.at ("filename"));
		else if (type.contains ("name"))
			item.filename = detail::Filename (type.at ("name"));
		auto decoded = detail::Decode (data, fields.encoding);
		if (!decoded) return false;
		item.size = decoded->size ();
		item.data = std::move (*decoded);
		detail::WipeString (*decoded);
		attachments.push_back (std::move (item));
		return true;
	}

	bool Part (std::string_view data, unsigned depth, unsigned & parts, Context context, bool digest = false,
		bool securityLeaf = false)
	{
		if (++parts > MaxParts || depth > MaxPartDepth) return false;
		const auto wire = data;
		const bool inner = context == Context::ProtectedEntity;
		detail::HeaderBlock fields;
		if (depth && data.starts_with ("\r\n"))
			data.remove_prefix (2);
		else
		{
			const auto split = data.find ("\r\n\r\n");
			if (split > MaxHeaderBlock) return false;
			const auto rawHeaders = data.substr (0, split + 2);
			data.remove_prefix (split + 4);
			if (!detail::ParseHeaderBlock (rawHeaders, depth == 0, fields, depth ? nullptr : &reply, inner))
				return false;
		}
		if (depth == 0)
		{
			headers = std::move (fields.metadata);
			from = headers.from;
			subject = headers.subject;
		}
		if (securityLeaf)
		{
			// Validate the signature/control/ciphertext leaf without
			// exposing it as a user attachment for export.
			if (fields.type.empty () || fields.type.starts_with ("multipart/")) return false;
			auto decoded = detail::Decode (data, fields.encoding);
			if (!decoded) return false;
			if (!decoded->empty ()) OPENSSL_cleanse (decoded->data (), decoded->size ());
			return true;
		}
		// In multipart/digest, an untyped child is an encapsulated
		// message. Its internal headers must stay out of the body.
		if (digest && !fields.hasType) fields.type = "message/rfc822";
		const auto & media = fields.type;
		const auto & params = fields.typeParams;
		// A single verification result cannot describe another
		// security multipart hidden among the displayed children.
		if (inner && ((!depth && !fields.hasType) || media == "multipart/signed" || media == "multipart/encrypted"
			|| media == "application/pgp-signature" || media == "application/pgp-encrypted")) return false;
		if ((!fields.disposition.empty () && fields.disposition != "inline") || params.contains ("name")
			|| detail::HasExtendedParameter (params, "name")
			|| fields.dispositionParams.contains ("filename")
			|| detail::HasExtendedParameter (fields.dispositionParams, "filename"))
		{
			if (inner && media.starts_with ("multipart/")) return false;
			return AddAttachment (data, fields);
		}
		if (media.starts_with ("multipart/"))
		{
			if (!fields.encoding.empty () && fields.encoding != "7bit" && fields.encoding != "8bit") return false;
			if (!params.contains ("boundary")) return false;
			const auto & boundary = params.at ("boundary");
			if (!depth && detail::PgpEnvelope (fields))
			{
				const auto pair = detail::SecurityParts (data, boundary);
				if (!pair) return false;
				protectedMime = wire;
				// Share one tree budget across the content and security
				// leaf. Security leaves stay out of the exportable attachment
				// list; encrypted control/ciphertext leaves are parsed only
				// for structural validation.
				if (++parts > MaxParts) return false;
				unsigned leafParts = 0;
				if (fields.type == "multipart/signed")
				{
					if (!Part ((*pair)[0], 1, parts, context)) return false;
					if (!Part ((*pair)[1], 1, leafParts, context, false, true) || leafParts != 1) return false;
					return true;
				}
				if (!Part ((*pair)[0], 1, parts, context, false, true)
					|| !Part ((*pair)[1], 1, leafParts, context, false, true) || leafParts != 1)
					return false;
				return true;
			}
			return detail::Multipart (data, boundary, [&] (std::string_view part)
				{ return Part (part, depth + 1, parts, context, media == "multipart/digest"); }, inner);
		}
		const bool html = media == "text/html";
		if (!media.empty () && media != "text/plain" && !html) return AddAttachment (data, fields);
		if (html) htmlSeen = true;
		textSeen = true;
		// Check the transfer encoding and charset of every
		// protected text alternative, including hidden ones.
		const bool display = body.empty () || (htmlProjection && !html);
		if (display || inner)
		{
			auto decoded = detail::Decode (data, fields.encoding);
			if (!decoded) return false;
			const auto clearBytes = modern::ScopeExit ([&] { OPENSSL_cleanse (decoded->data (), decoded->size ()); });
			std::string_view charset;
			if (const auto it = params.find ("charset"); it != params.end ()) charset = it->second;
			auto text = detail::Utf8 (*decoded, charset);
			if (!text) return false;
			const auto clearText = modern::ScopeExit ([&]
				{ if (text) OPENSSL_cleanse (text->data (), text->size ()); });
			if (!display) return true;
			if (html)
			{
				auto projection = detail::HtmlText (*text);
				OPENSSL_cleanse (text->data (), text->size ());
				text = std::move (projection);
			}
			if (text && !text->empty ())
			{
				OPENSSL_cleanse (body.data (), body.size ());
				body = Display (*text, true);
				htmlProjection = html;
			}
		}
		return true;
	}
};
}
