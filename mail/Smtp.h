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
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include "../libi2pd/Modern.h"
#include "MailCommon.h"
#include "Mime.h"

namespace i2p::mail
{
inline constexpr size_t MaxSubject = 512;
inline constexpr size_t MaxBody = 16384;
inline constexpr size_t MaxRecipientField = MaxRecipients * 80;
inline constexpr size_t MaxOutgoingBytes = 128 * 1024;
// Plain mixed content uses a root, the text body and the enclosures.
// A signed envelope adds its own root and detached signature leaf, so
// reserve four parts to keep every admitted draft parseable when signed.
inline constexpr size_t MaxEnclosures = MaxParts - 4;

/// Caller-owned bytes and a display label. No filesystem access.
struct Enclosure
{
	std::string filename, data;
};

/// Each recipient field holds comma-separated local accounts
/// with optional mail.i2p domains. The encoder validates every
/// field before any SMTP command and keeps Bcc envelope-only.
struct Outgoing
{
	std::string to, cc, bcc, subject, body;
	std::vector<Enclosure> attachments;
};

namespace detail
{
	struct Submission
	{
		std::string data;
		std::vector<std::string> recipients;
		size_t entityOffset = 0;

		Submission () = default;
		Submission (std::string body, std::vector<std::string> envelope, size_t offset)
			: data (std::move (body)), recipients (std::move (envelope)), entityOffset (offset)
		{
		}
		Submission (const Submission &) = delete;
		Submission & operator= (const Submission &) = delete;
		Submission (Submission && other) noexcept { MoveFrom (std::move (other)); }
		Submission & operator= (Submission && other) noexcept
		{
			if (this == &other) return *this;
			Clear ();
			MoveFrom (std::move (other));
			return *this;
		}
		~Submission () { Clear (); }

		void Clear () noexcept
		{
			if (!data.empty ()) OPENSSL_cleanse (data.data (), data.size ());
			data.clear ();
			for (auto & recipient : recipients)
				if (!recipient.empty ()) OPENSSL_cleanse (recipient.data (), recipient.size ());
			recipients.clear ();
			entityOffset = 0;
		}

	private:
		void MoveFrom (Submission && other) noexcept
		{
			Clear ();
			data.swap (other.data);
			recipients.swap (other.recipients);
			entityOffset = std::exchange (other.entityOffset, 0);
		}
	};

	/// Keep account case on the wire. Reject repeated addresses
	/// across all lists, including case variants of a blind copy.
	inline void AppendRecipients (Submission & result, std::string_view field, std::string_view label)
	{
		if (field.empty ()) return;
		Require (field.size () <= MaxRecipientField, Reason::TooLarge);
		bool first = true;
		for (;;)
		{
			Require (result.recipients.size () < MaxRecipients, Reason::TooLarge);
			const auto comma = field.find (',');
			auto address = Trim (field.substr (0, comma));
			if (auto at = address.find ('@'); at != address.npos)
			{
				Require (Lower (address.substr (at)) == "@mail.i2p", Reason::InvalidInput);
				address = address.substr (0, at);
			}
			Require (Account (address), Reason::InvalidInput);
			const auto folded = Lower (address);
			for (const auto & existing : result.recipients)
				Require (Lower (existing) != folded, Reason::InvalidInput);
			result.recipients.emplace_back (address);
			if (!label.empty ())
			{
				result.data.append (first ? label : ",\r\n ");
				result.data.append ("<").append (address).append ("@mail.i2p>");
			}
			if (comma == field.npos) break;
			field.remove_prefix (comma + 1);
			first = false;
		}
		if (!label.empty ()) result.data += "\r\n";
	}

	/// RFC 5322 date in UTC. Neither LC_TIME nor the machine's
	/// local offset determines the outgoing representation.
	inline std::string MailDate ()
	{
		const auto now = std::time (nullptr);
		Require (now != static_cast<std::time_t> (-1));
		std::tm stamp { };
#ifdef _WIN32
		Require (gmtime_s (&stamp, &now) == 0);
#else
		Require (gmtime_r (&now, &stamp) != nullptr);
#endif
		constexpr std::array days { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
		constexpr std::array months { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
			"Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
		Require (stamp.tm_wday >= 0 && stamp.tm_wday < 7);
		Require (stamp.tm_mon >= 0 && stamp.tm_mon < 12 && stamp.tm_year >= 0 && stamp.tm_year <= 8099);
		std::array<char, 48> date { };
		const int used = std::snprintf (date.data (), date.size (), "%s, %02d %s %04d %02d:%02d:%02d +0000",
			days[static_cast<size_t> (stamp.tm_wday)], stamp.tm_mday, months[static_cast<size_t> (stamp.tm_mon)],
			stamp.tm_year + 1900, stamp.tm_hour, stamp.tm_min, stamp.tm_sec);
		Require (used > 0 && static_cast<size_t> (used) < date.size ());
		return { date.data (), static_cast<size_t> (used) };
	}

	/// RFC 2045 wraps base64 at 76 ASCII characters.
	inline void AppendBase64 (std::string & result, std::string_view input)
	{
		Require (!input.empty () && input.size () <= 57);
		std::array<unsigned char, 77> encoded { };
		const auto clear = modern::ScopeExit ([&] { OPENSSL_cleanse (encoded.data (), encoded.size ()); });
		const auto used = EVP_EncodeBlock (
			encoded.data (), reinterpret_cast<const unsigned char *> (input.data ()), static_cast<int> (input.size ()));
		Require (used > 0 && static_cast<size_t> (used) < encoded.size ());
		result.append (reinterpret_cast<const char *> (encoded.data ()), static_cast<size_t> (used));
	}

	// Normalize text before base64 encoding. A CRLF may span two
	// chunks. Keep only one chunk of extra plaintext at a time.
	inline void AppendText (std::string & result, std::string_view input)
	{
		std::array<char, 57> chunk { };
		const auto clear = modern::ScopeExit ([&] { OPENSSL_cleanse (chunk.data (), chunk.size ()); });
		size_t used = 0;
		const auto flush = [&]
		{
			AppendBase64 (result, { chunk.data (), used });
			result += "\r\n";
			used = 0;
		};
		const auto push = [&] (char c)
		{
			chunk[used++] = c;
			if (used == chunk.size ()) flush ();
		};
		for (char c : input)
		{
			if (c == '\n') push ('\r');
			push (c);
		}
		if (used) flush ();
	}

	inline void AppendLines (std::string & result, std::string_view input)
	{
		if (input.empty ()) result += "\r\n";
		for (size_t pos = 0; pos < input.size (); pos += 57)
		{
			AppendBase64 (result, input.substr (pos, 57));
			result += "\r\n";
		}
	}

	/// Split validated UTF-8 before encoding. The field name and
	/// each word together fit the RFC 2047 line and word limits.
	/// An empty subject remains a valid empty Subject field.
	inline void AppendSubject (std::string & result, std::string_view subject)
	{
		result += "Subject:";
		if (subject.empty ())
		{
			result += "\r\n";
			return;
		}
		while (!subject.empty ())
		{
			auto count = std::min<size_t> (39, subject.size ());
			while (count && count < subject.size () && (static_cast<unsigned char> (subject[count]) & 0xc0) == 0x80)
				--count;
			Require (count != 0);
			result += " =?UTF-8?B?";
			AppendBase64 (result, subject.substr (0, count));
			result += "?=\r\n";
			subject.remove_prefix (count);
		}
	}

	/// RFC 2231 filename*. Encode every nonportable byte, even
	/// quotes and semicolons. Older readers get a neutral name.
	inline void AppendFilename (std::string & result, std::string_view filename)
	{
		Require (!filename.empty () && filename.size () <= MaxFilename && filename != "." && filename != ".."
				&& filename.find_first_of ("/\\:") == filename.npos && Display (filename, false) == filename,
			Reason::InvalidInput);
		constexpr std::string_view hex = "0123456789ABCDEF";
		result += "Content-Disposition: attachment;\r\n filename=\"attachment.bin\";\r\n filename*=UTF-8''";
		for (const char c : filename)
		{
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
				|| c == '.' || c == '-' || c == '_')
				result += c;
			else
			{
				const auto byte = static_cast<unsigned char> (c);
				result += '%';
				result += hex[byte >> 4];
				result += hex[byte & 15];
			}
		}
		result += "\r\n";
	}

	inline Submission Prepare (std::string_view name, const Outgoing & outgoing)
	{
		Require (outgoing.subject.size () <= MaxSubject && outgoing.body.size () <= MaxBody
				&& outgoing.attachments.size () <= MaxEnclosures,
			Reason::TooLarge);
		// An empty subject or body remains a valid RFC 5322/MIME
		// message; only the recipient envelope is required.
		Require (Account (name)
				&& Display (outgoing.subject, false) == outgoing.subject && Display (outgoing.body, true) == outgoing.body,
			Reason::InvalidInput);
		Submission result;
		auto & data = result.data;
		auto clear = modern::ScopeExit ([&] { OPENSSL_cleanse (data.data (), data.size ()); });
		data = "Date: " + MailDate () + "\r\nFrom: <" + std::string (name) + "@mail.i2p>\r\n";
		AppendRecipients (result, outgoing.to, "To: ");
		AppendRecipients (result, outgoing.cc, "Cc: ");
		AppendRecipients (result, outgoing.bcc, { });
		Require (!result.recipients.empty (), Reason::InvalidInput);
		AppendSubject (data, outgoing.subject);
		data += "MIME-Version: 1.0\r\n";
		result.entityOffset = data.size ();

		// The delimiter cannot occur at a line start in base64.
		// All variable part headers are encoded and indented.
		constexpr std::string_view boundary = "=_mixed_part";
		if (!outgoing.attachments.empty ())
		{
			data += "Content-Type: multipart/mixed; boundary=\"";
			data.append (boundary).append ("\"\r\n\r\n--").append (boundary).append ("\r\n");
		}
		data += "Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
		AppendText (data, outgoing.body);
		// Inside multipart/mixed, an empty body still needs its own
		// CRLF before the next delimiter so the header separator is
		// preserved after the delimiter's CRLF is removed.
		if (outgoing.body.empty () && !outgoing.attachments.empty ()) data += "\r\n";
		size_t remaining = MaxOutgoingBytes;
		for (const auto & item : outgoing.attachments)
		{
			Require (item.data.size () <= remaining, Reason::TooLarge);
			remaining -= item.data.size ();
			data.append ("--").append (boundary).append ("\r\nContent-Type: application/octet-stream\r\n");
			AppendFilename (data, item.filename);
			data += "Content-Transfer-Encoding: base64\r\n\r\n";
			AppendLines (data, item.data);
		}
		if (!outgoing.attachments.empty ()) data.append ("--").append (boundary).append ("--\r\n");
		Require (data.size () <= MaxMessage, Reason::TooLarge);
		Require (data.ends_with ("\r\n") && data.find ("\r\n.") == data.npos);
		clear.dismiss ();
		return result;
	}

	inline Outgoing Plain (std::string_view to, std::string_view subject, std::string_view body)
	{
		Require (to.size () <= MaxRecipientField && subject.size () <= MaxSubject && body.size () <= MaxBody,
			Reason::TooLarge);
		Outgoing result;
		result.to = to;
		result.subject = subject;
		result.body = body;
		return result;
	}

	struct Extensions
	{
		bool auth = false, login = false, plain = false, size = false;
		std::uint64_t limit = 0;

		void Add (std::string_view line)
		{
			const auto split = line.find (' ');
			const auto key = Lower (line.substr (0, split));
			// Some servers repeat AUTH as a legacy AUTH= line.
			// It cannot authorize login on its own.
			if (key.starts_with ("auth=")) return;
			Require (!key.empty () && key.front () != '-' && line.find ('\t') == line.npos
				&& key.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789-") == key.npos);
			auto arguments = split == line.npos ? std::string_view { } : Trim (line.substr (split + 1));
			if (key == "auth")
			{
				Require (!auth && !arguments.empty ());
				auth = true;
				while (!arguments.empty ())
				{
					const auto next = arguments.find (' ');
					const auto mechanism = Lower (arguments.substr (0, next));
					Require (!mechanism.empty () && mechanism.size () <= 20
						&& mechanism.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789-_") == mechanism.npos);
					if (mechanism == "login") login = true;
					else if (mechanism == "plain") plain = true;
					if (next == arguments.npos) break;
					arguments = Trim (arguments.substr (next + 1));
				}
			}
			else if (key == "size")
			{
				Require (!size);
				size = true;
				if (!arguments.empty ())
				{
					const auto end = arguments.data () + arguments.size ();
					const auto parsed = std::from_chars (arguments.data (), end, limit);
					Require (parsed.ec == std::errc { } && parsed.ptr == end);
				}
			}
		}
	};

	/// RFC 5321 multiline replies repeat the same code. The EHLO
	/// greeting line is never interpreted as an extension.
	template <class Channel>
	unsigned Reply (Channel & channel, Extensions * extensions = nullptr, bool challenge = false)
	{
		unsigned code = 0;
		for (size_t i = 0; i < 32; ++i)
		{
			const auto line = ReadLine (channel);
			Require (line.size () >= 3 && line.size () <= 510);
			const auto current = ParseUnsigned (std::string_view (line).substr (0, 3));
			// RFC 5321 section 4.2 restricts the second digit to 0..5.
			// After DATA a malformed reply leaves delivery uncertain.
			Require (current && *current >= 200 && *current <= 599 && line[1] <= '5' && (!i || *current == code));
			code = static_cast<unsigned> (*current);
			if (line.size () == 3) return code;
			Require (line[3] == ' ' || line[3] == '-');
			const auto text = std::string_view (line).substr (4);
			// RFC 4954 section 4. Cancel a malformed challenge
			// before releasing the corresponding credential.
			if (challenge && code == 334 && (line[3] != ' ' || !CanonicalBase64 (text)))
			{
				channel.Send ("*\r\n");
				throw Failure { Reason::Protocol };
			}
			for (const char c : text) Require (c == '\t' || (c >= 32 && c <= 126));
			if (extensions && code == 250 && i) extensions->Add (text);
			if (line[3] == ' ') return code;
		}
		throw Failure { };
	}

	inline void Expect (unsigned reply, unsigned expected, Reason reason)
	{
		if (reply != expected) throw Failure { reason, reply >= 400 ? reply : 0 };
	}

	template <class Channel> void LoginResponse (Channel & channel, std::string_view input)
	{
		Require (!input.empty () && input.size () <= 128);
		Expect (Reply (channel, nullptr, true), 334, Reason::Authentication);
		Secret response;
		const int written = EVP_EncodeBlock (reinterpret_cast<unsigned char *> (response.bytes.data ()),
			reinterpret_cast<const unsigned char *> (input.data ()), static_cast<int> (input.size ()));
		Require (written > 0 && static_cast<size_t> (written) < response.bytes.size ());
		response.used = static_cast<size_t> (written);
		channel.Send (response.View ());
		channel.Send ("\r\n");
	}

	template <class Channel> void PlainResponse (Channel & channel, std::string_view name, std::string_view password)
	{
		Require (!name.empty () && !password.empty () && name.size () + password.size () + 2 <= MaxMessage);
		Expect (Reply (channel, nullptr, true), 334, Reason::Authentication);
		// SASL PLAIN payload: authzid NUL authcid NUL password. The leading
		// NUL leaves authorization to the authenticated account; Secret is
		// value-initialized, so both separators are already zero.
		Secret raw, encoded;
		raw.used = name.size () + password.size () + 2;
		const auto length = 4 * ((raw.used + 2) / 3);
		Require (raw.used <= raw.bytes.size () && length < encoded.bytes.size ());
		std::copy (name.begin (), name.end (), raw.bytes.data () + 1);
		std::copy (password.begin (), password.end (), raw.bytes.data () + name.size () + 2);
		const int written = EVP_EncodeBlock (reinterpret_cast<unsigned char *> (encoded.bytes.data ()),
			reinterpret_cast<const unsigned char *> (raw.bytes.data ()), static_cast<int> (raw.used));
		Require (written > 0 && static_cast<size_t> (written) == length);
		encoded.used = length;
		std::string line (encoded.View ());
		const auto clear = modern::ScopeExit ([&] { OPENSSL_cleanse (line.data (), line.size ()); });
		line += "\r\n";
		channel.Send (line);
	}
}

/// Return an owning wire message for local preflight. There is
/// no SMTP terminator or blind recipient header in the result.
inline std::string Draft (std::string_view name, const Outgoing & outgoing)
{
	return detail::Prepare (name, outgoing).data;
}

inline std::string Draft (std::string_view name, std::string_view to, std::string_view subject, std::string_view body)
{
	return Draft (name, detail::Plain (to, subject, body));
}

namespace detail
{
/// Submit exactly once through a caller-owned trusted channel.
/// AUTH LOGIN and AUTH PLAIN only encode credentials. This layer has no TLS.
/// Discard the channel on every return or exception. A final
/// 250 confirms server acceptance, never recipient delivery.
template <class Channel>
void Transmit (Channel & channel, std::string_view name, std::string_view password, const Submission & submission)
{
	Credentials (name, password);
	// Both encoders produce a seven-bit entity. Recheck the boundary
	// before authentication, including lines in third-party ASCII armor.
	const std::string_view wire = submission.data;
	Require (wire.size () <= MaxMessage && submission.recipients.size () <= MaxRecipients, Reason::TooLarge);
	Require (!submission.recipients.empty () && std::ranges::all_of (submission.recipients, Account)
		&& submission.entityOffset && submission.entityOffset < wire.size ()
		&& wire.substr (0, submission.entityOffset).ends_with ("\r\nMIME-Version: 1.0\r\n")
		&& wire.ends_with ("\r\n") && !wire.starts_with ('.') && wire.find ("\r\n.") == wire.npos,
		Reason::InvalidInput);
	for (auto lines = wire; !lines.empty ();)
	{
		const auto end = lines.find ("\r\n");
		Require (end <= MaxHeaderLine && std::ranges::all_of (lines.substr (0, end),
			[] (char c) { return c == '\t' || (c >= ' ' && c <= '~'); }), Reason::InvalidInput);
		lines.remove_prefix (end + 2);
	}
	detail::Expect (detail::Reply (channel), 220, Reason::Rejected);
	channel.Send ("EHLO localhost\r\n");
	detail::Extensions extensions;
	detail::Expect (detail::Reply (channel, &extensions), 250, Reason::Unsupported);
	Require (extensions.login || extensions.plain, Reason::Unsupported);
	Require (!extensions.limit || submission.data.size () <= extensions.limit, Reason::TooLarge);
	// Prefer AUTH LOGIN when both mechanisms are advertised. AUTH PLAIN
	// is used only when explicitly advertised and still expects the
	// 334 challenge before the encoded payload is sent.
	if (extensions.login)
	{
		channel.Send ("AUTH LOGIN\r\n");
		detail::LoginResponse (channel, name);
		detail::LoginResponse (channel, password);
	}
	else
	{
		channel.Send ("AUTH PLAIN\r\n");
		detail::PlainResponse (channel, name, password);
	}
	detail::Expect (detail::Reply (channel), 235, Reason::Authentication);
	std::string sender = "MAIL FROM:<" + std::string (name) + "@mail.i2p>";
	if (extensions.size) sender += " SIZE=" + std::to_string (submission.data.size ());
	channel.Send (sender + "\r\n");
	detail::Expect (detail::Reply (channel), 250, Reason::Rejected);
	for (const auto & recipient : submission.recipients)
	{
		channel.Send ("RCPT TO:<" + recipient + "@mail.i2p>\r\n");
		const auto reply = detail::Reply (channel);
		// RFC 5321 section 4.1.1.3: 251 forwarding and 252 unverified
		// recipient are positive acceptance replies just like 250.
		Require (reply == 250 || reply == 251 || reply == 252, Reason::Recipient);
	}
	channel.Send ("DATA\r\n");
	detail::Expect (detail::Reply (channel), 354, Reason::Rejected);
	unsigned finalReply = 0;
	try
	{
		channel.Send (submission.data);
		channel.Send (".\r\n");
		finalReply = detail::Reply (channel);
	}
	catch (...)
	{
		throw Failure { Reason::DeliveryUnknown };
	}
	if (finalReply >= 400) throw Failure { Reason::Rejected, finalReply };
	Require (finalReply == 250, Reason::DeliveryUnknown);
	try
	{
		channel.Send ("QUIT\r\n");
		(void)detail::Reply (channel);
	}
	catch (...)
	{
		// A failed QUIT cannot undo acceptance or justify a retry.
	}
}
}

template <class Channel>
void Send (Channel & channel, std::string_view name, std::string_view password, const Outgoing & outgoing)
{
	Credentials (name, password);
	detail::Transmit (channel, name, password, detail::Prepare (name, outgoing));
}

template <class Channel>
void Send (Channel & channel, std::string_view name, std::string_view password, std::string_view to,
	std::string_view subject, std::string_view body)
{
	Send (channel, name, password, detail::Plain (to, subject, body));
}
}
