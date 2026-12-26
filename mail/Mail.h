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
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/crypto.h>
#include "Mime.h"

namespace i2p::mail
{
	inline constexpr size_t MaxLine = 2048;
	inline constexpr size_t MaxMessages = 1024;
	inline constexpr size_t MaxUidlLength = 70;
	inline constexpr size_t MaxCapabilities = 64;
	inline constexpr size_t MaxCapabilityLine = 256;

	enum class Service { POP3, SMTP };

	/// A line protocol failure carries no remote or account data.
	struct Failure {};

	inline void Require (bool condition)
	{
		if (!condition) throw Failure {};
	}

	/// Fixed storage keeps password input and AUTH responses from
	/// moving through stale string allocations. Views borrow it.
	struct Secret
	{
		std::array<char, 256> bytes {};
		size_t used = 0;
		Secret () = default;
		Secret (const Secret &) = delete;
		Secret & operator= (const Secret &) = delete;
		~Secret () { OPENSSL_cleanse (bytes.data (), bytes.size ()); }
		std::string_view View () const { return { bytes.data (), used }; }
	};

	inline bool Account (std::string_view name)
	{
		return !name.empty () && name.size () <= 64 && !name.starts_with ('.') && !name.ends_with ('.')
			&& name.find ("..") == name.npos
			&& name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == name.npos;
	}

	inline void Credentials (std::string_view name, std::string_view password)
	{
		Require (Account (name) && !password.empty () && password.size () <= 128 &&
			std::all_of (password.begin (), password.end (), [] (char c) { return c >= 32 && c <= 126; }));
	}

	/// Read one bounded response line. Channel::Line strips CRLF; the
	/// local checks enforce the same line bound for scripted channels.
	template<class Channel>
	std::string ReadLine (Channel & channel)
	{
		auto line = channel.Line ();
		Require (line.size () <= MaxLine && line.find ('\0') == line.npos &&
			line.find ('\r') == line.npos && line.find ('\n') == line.npos);
		return line;
	}

	inline bool Success (std::string_view line)
	{
		return line == "+OK" || line.starts_with ("+OK ");
	}

	inline bool ErrorReply (std::string_view line)
	{
		return line == "-ERR" || line.starts_with ("-ERR ");
	}

	template<class Channel>
	std::string ExpectSuccess (Channel & channel)
	{
		auto line = ReadLine (channel);
		Require (Success (line));
		return line;
	}

	inline std::optional<size_t> ParseUnsigned (std::string_view data)
	{
		if (data.empty ()) return std::nullopt;
		size_t value {};
		const auto parsed = std::from_chars (data.data (), data.data () + data.size (), value);
		if (parsed.ec != std::errc {} || parsed.ptr != data.data () + data.size ()) return std::nullopt;
		return value;
	}

	inline std::pair<std::string_view, std::string_view> Pair (std::string_view line)
	{
		const auto space = line.find (' ');
		Require (space != line.npos && space && space + 1 < line.size ());
		const auto first = line.substr (0, space);
		const auto second = line.substr (space + 1);
		Require (second.find (' ') == second.npos);
		return { first, second };
	}

	/// Dot-stuffing is reversed per line; a lone dot terminates.
	template<class Channel>
	std::optional<std::string> NextMultilineLine (Channel & channel)
	{
		auto line = ReadLine (channel);
		if (line == ".") return std::nullopt;
		if (line.starts_with ('.'))
		{
			Require (line.starts_with (".."));
			line.erase (0, 1);
		}
		return line;
	}

	/// Read a bounded multiline message; 256 KiB is the hard ceiling.
	template<class Channel>
	std::string ReadMessageLines (Channel & channel)
	{
		std::string message;
		for (;;)
		{
			auto line = NextMultilineLine (channel);
			if (!line) break;
			Require (message.size () + line->size () + 2 <= MaxMessage);
			message.append (*line).append ("\r\n");
		}
		return message;
	}

	struct Capabilities
	{
		bool pipelining = false;
		bool uidl = false;
		bool top = false;
	};

	struct Status
	{
		unsigned count = 0;
		size_t size = 0;
	};

	struct Listing
	{
		unsigned number = 0;
		size_t size = 0;
	};

	struct UidlEntry
	{
		unsigned number = 0;
		std::string id;
	};

	struct Summary
	{
		unsigned number = 0;
		size_t size = 0;
		std::string uid;
		Headers headers;
	};

	/// UIDL is an opaque display identifier, never a path or key.
	inline bool CanonicalUidl (std::string_view id)
	{
		return !id.empty () && id.size () <= MaxUidlLength &&
			std::all_of (id.begin (), id.end (), [] (char c) { return c >= 33 && c <= 126; });
	}

	/// One bounded POP3 transaction. It never sends DELE, keeps the
	/// mailbox unchanged and stores no credentials after Login.
	template<class Channel>
	class Pop3Session
	{
		Channel & m_Channel;
		Capabilities m_Caps {};

		void ReadCapabilities ()
		{
			std::vector<std::string> seen;
			unsigned lines = 0;
			for (;;)
			{
				auto line = NextMultilineLine (m_Channel);
				if (!line) break;
				if (++lines > MaxCapabilities) throw Failure {};
				Require (!line->empty () && line->size () <= MaxCapabilityLine);
				for (char c : *line) Require (c >= 32 && c <= 126);
				const auto space = line->find (' ');
				const auto token = line->substr (0, space);
				Require (!token.empty ());
				auto lower = token;
				for (auto & c : lower) if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
				for (const auto & name : seen) Require (name != lower);
				seen.push_back (lower);
				if (lower == "pipelining") m_Caps.pipelining = true;
				else if (lower == "uidl") m_Caps.uidl = true;
				else if (lower == "top") m_Caps.top = true;
			}
		}

		size_t ListedSize (const std::string & id)
		{
			m_Channel.Send ("LIST " + id + "\r\n");
			const auto line = ExpectSuccess (m_Channel);
			const auto prefix = "+OK " + id + " ";
			Require (line.starts_with (prefix));
			auto size = ParseUnsigned (std::string_view (line).substr (prefix.size ()));
			Require (size && *size <= MaxMessage);
			return *size;
		}

		Headers RetrieveHeaders (const std::string & id)
		{
			ListedSize (id);
			m_Channel.Send ("RETR " + id + "\r\n");
			ExpectSuccess (m_Channel);
			auto data = ReadMessageLines (m_Channel);
			auto parsed = Headers::Parse (data);
			Require (parsed.has_value ());
			return *parsed;
		}

	public:
		explicit Pop3Session (Channel & channel) : m_Channel (channel) {}

		Capabilities Caps () const { return m_Caps; }

		/// Greeting, optional bounded CAPA, USER and PASS. Credentials
		/// are sent once and never retained by the session.
		void Login (std::string_view name, std::string_view password, bool probeCapabilities = true)
		{
			Credentials (name, password);
			Require (Success (ReadLine (m_Channel)));
			m_Caps = {};
			if (probeCapabilities)
			{
				m_Channel.Send ("CAPA\r\n");
				const auto reply = ReadLine (m_Channel);
				if (!ErrorReply (reply))
				{
					Require (Success (reply));
					ReadCapabilities ();
				}
			}
			m_Channel.Send ("USER ");
			m_Channel.Send (name);
			m_Channel.Send ("\r\n");
			ExpectSuccess (m_Channel);
			m_Channel.Send ("PASS ");
			m_Channel.Send (password);
			m_Channel.Send ("\r\n");
			ExpectSuccess (m_Channel);
		}

		Status Stat ()
		{
			m_Channel.Send ("STAT\r\n");
			const auto line = ExpectSuccess (m_Channel);
			Require (line.starts_with ("+OK "));
			const auto [countText, sizeText] = Pair (std::string_view (line).substr (4));
			const auto count = ParseUnsigned (countText);
			const auto size = ParseUnsigned (sizeText);
			Require (count && size && *count <= MaxMessages);
			return { static_cast<unsigned> (*count), *size };
		}

		/// LIST scan with 1..N numbering and the 256 KiB advertised
		/// size bound. No deletion or mailbox mutation is issued.
		std::vector<Listing> List ()
		{
			m_Channel.Send ("LIST\r\n");
			ExpectSuccess (m_Channel);
			std::vector<Listing> result;
			for (;;)
			{
				auto line = NextMultilineLine (m_Channel);
				if (!line) break;
				Require (result.size () < MaxMessages);
				const auto [numberText, sizeText] = Pair (*line);
				const auto number = ParseUnsigned (numberText);
				const auto size = ParseUnsigned (sizeText);
				Require (number && *number == result.size () + 1);
				Require (size && *size <= MaxMessage);
				result.push_back ({ static_cast<unsigned> (*number), *size });
			}
			return result;
		}

		/// UIDL is optional; nullopt means CAPA did not advertise it.
		std::optional<std::vector<UidlEntry>> Uidl ()
		{
			if (!m_Caps.uidl) return std::nullopt;
			m_Channel.Send ("UIDL\r\n");
			ExpectSuccess (m_Channel);
			std::vector<UidlEntry> result;
			for (;;)
			{
				auto line = NextMultilineLine (m_Channel);
				if (!line) break;
				Require (result.size () < MaxMessages);
				const auto [numberText, id] = Pair (*line);
				const auto number = ParseUnsigned (numberText);
				Require (number && *number == result.size () + 1);
				Require (CanonicalUidl (id));
				for (const auto & entry : result)
					Require (std::string_view (entry.id) != id);
				result.push_back ({ static_cast<unsigned> (*number), std::string (id) });
			}
			return result;
		}

		/// TOP n 0 returns bounded headers; an unsupported TOP falls
		/// back to RETR with the advertised size checked first.
		Headers FetchHeaders (unsigned number)
		{
			Require (number > 0);
			const auto id = std::to_string (number);
			if (m_Caps.top)
			{
				m_Channel.Send ("TOP " + id + " 0\r\n");
				const auto reply = ReadLine (m_Channel);
				if (Success (reply))
				{
					auto data = ReadMessageLines (m_Channel);
					auto parsed = Headers::Parse (data);
					Require (parsed.has_value ());
					return *parsed;
				}
				Require (ErrorReply (reply));
			}
			return RetrieveHeaders (id);
		}

		Message Retrieve (unsigned number)
		{
			Require (number > 0);
			const auto id = std::to_string (number);
			ListedSize (id);
			m_Channel.Send ("RETR " + id + "\r\n");
			ExpectSuccess (m_Channel);
			auto data = ReadMessageLines (m_Channel);
			auto parsed = Message::Parse (data);
			Require (parsed.has_value ());
			return *parsed;
		}

		std::vector<Summary> Summaries (bool includeHeaders = true)
		{
			const auto status = Stat ();
			auto listings = List ();
			Require (status.count == listings.size ());
			auto uidls = Uidl ();
			if (uidls) Require (uidls->size () == listings.size ());
			std::vector<Summary> result;
			result.reserve (listings.size ());
			for (size_t i = 0; i < listings.size (); ++i)
			{
				Summary item;
				item.number = listings[i].number;
				item.size = listings[i].size;
				if (uidls)
				{
					Require ((*uidls)[i].number == item.number);
					item.uid = (*uidls)[i].id;
				}
				if (includeHeaders) item.headers = FetchHeaders (item.number);
				result.push_back (std::move (item));
			}
			return result;
		}

		/// RSET clears transient transaction state. There is no DELE
		/// primitive, so the mailbox is never modified.
		void Reset ()
		{
			m_Channel.Send ("RSET\r\n");
			ExpectSuccess (m_Channel);
		}

		void Quit ()
		{
			m_Channel.Send ("QUIT\r\n");
			ExpectSuccess (m_Channel);
		}
	};

	struct MailboxList
	{
		Capabilities capabilities;
		std::vector<Summary> messages;
	};

	/// Authenticate, list bounded summaries and quit. No message is
	/// deleted and credentials are never retained after the call.
	template<class Channel>
	MailboxList ListMailbox (Channel & channel, std::string_view name,
		std::string_view password, bool includeHeaders = true)
	{
		Pop3Session<Channel> session (channel);
		session.Login (name, password);
		MailboxList result;
		result.capabilities = session.Caps ();
		result.messages = session.Summaries (includeHeaders);
		session.Quit ();
		return result;
	}

	/// One POP3 session selects an explicit index, or the newest
	/// message for index zero. Check the advertised size before
	/// retrieval and enforce a second bound on the actual reply.
	/// LIST must echo the requested id; the message stays on the server
	/// (no DELE) and dot-stuffed lines are unstuffed while reading.
	template<class Channel>
	std::pair<unsigned, Message> Read (Channel & channel, std::string_view name,
		std::string_view password, unsigned number)
	{
		Credentials (name, password);
		auto ok = [&] ()
		{
			auto line = ReadLine (channel);
			Require (line == "+OK" || line.starts_with ("+OK "));
			return line;
		};
		ok ();
		channel.Send ("USER ");
		channel.Send (name);
		channel.Send ("\r\n");
		ok ();
		channel.Send ("PASS ");
		channel.Send (password);
		channel.Send ("\r\n");
		ok ();
		channel.Send ("STAT\r\n");
		auto stat = ok ();
		auto first = [] (std::string_view data)
		{
			unsigned value {};
			const auto end = data.data () + data.size ();
			const auto parsed = std::from_chars (data.data (), end, value);
			Require (parsed.ec == std::errc {} && (parsed.ptr == end || *parsed.ptr == ' '));
			return value;
		};
		Require (stat.size () > 4);
		auto count = first (std::string_view (stat).substr (4));
		if (!count) return {};
		if (!number) number = count;
		Require (number <= count);
		const auto id = std::to_string (number);
		channel.Send ("LIST " + id + "\r\n");
		auto list = ok ();
		const auto prefix = "+OK " + id + " ";
		Require (list.starts_with (prefix));
		const auto size = first (std::string_view (list).substr (prefix.size ()));
		Require (size && size <= MaxMessage);
		channel.Send ("RETR " + id + "\r\n");
		ok ();
		auto message = ReadMessageLines (channel);
		channel.Send ("QUIT\r\n");
		auto parsed = Message::Parse (message);
		Require (parsed.has_value ());
		return { number, std::move (*parsed) };
	}

	/// Encode a bounded UTF-8 draft as plain text with no local
	/// hostname, timezone, external recipient or attachment.
	inline std::string Draft (std::string_view name, std::string_view to, std::string_view subject,
		std::string_view body)
	{
		Require (Account (name) && Account (to) && !subject.empty () && subject.size () <= 45 &&
			!body.empty () && body.size () <= 16384);
		Require (Display (subject, false) == subject && Display (body, true) == body);
		const auto now = std::time (nullptr);
		auto stamp = std::gmtime (&now);
		std::array<char, 64> date {};
		// The standalone UI keeps LC_TIME at the default C locale.
		Require (stamp && std::strftime (date.data (), date.size (), "%a, %d %b %Y %H:%M:%S +0000", stamp));
		auto encode = [] (std::string_view input)
		{
			Require (!input.empty () && input.size () <= 57);
			std::array<unsigned char, 80> output {};
			const int written = EVP_EncodeBlock (output.data (), reinterpret_cast<const unsigned char *> (input.data ()),
				static_cast<int> (input.size ()));
			Require (written > 0 && static_cast<size_t> (written) < output.size ());
			return std::string (reinterpret_cast<char *> (output.data ()), static_cast<size_t> (written));
		};
		std::string draft = std::string ("Date: ") + date.data () + "\r\nFrom: <" + std::string (name)
			+ "@mail.i2p>\r\nTo: <" + std::string (to) + "@mail.i2p>\r\nSubject: =?UTF-8?B?" + encode (subject)
			+ "?=\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=UTF-8\r\n"
			"Content-Transfer-Encoding: base64\r\n\r\n";
		std::string normalized;
		for (char c : body)
		{
			if (c == '\n') normalized += '\r';
			normalized += c;
		}
		for (size_t pos = 0; pos < normalized.size (); pos += 57)
			draft += encode (std::string_view (normalized).substr (pos, 57)) + "\r\n";
		return draft;
	}

	/// One SMTP transaction. After DATA a failed connection leaves
	/// delivery unknown. Never retry a submission automatically.
	/// AUTH LOGIN sends base64 credentials with no transport security;
	/// callers must use the loopback-only Tunnel. Multi-line replies are
	/// accepted for up to 32 reply lines total.
	template<class Channel>
	void Send (Channel & channel, std::string_view name, std::string_view password, std::string_view to,
		std::string_view subject, std::string_view body)
	{
		Credentials (name, password);
		const auto draft = Draft (name, to, subject, body);
		auto expect = [&] (std::string_view code)
		{
			for (unsigned i = 0; i < 32; ++i)
			{
				const auto line = ReadLine (channel);
				Require (line.starts_with (code));
				if (line.size () == 3 || line[3] == ' ') return;
				Require (line[3] == '-');
			}
			throw Failure {};
		};
		auto login = [&] (std::string_view input)
		{
			Require (!input.empty () && input.size () <= 128);
			Secret response;
			auto size = EVP_EncodeBlock (reinterpret_cast<unsigned char *> (response.bytes.data ()),
				reinterpret_cast<const unsigned char *> (input.data ()), static_cast<int> (input.size ()));
			Require (size > 0 && static_cast<size_t> (size) < response.bytes.size ());
			response.used = static_cast<size_t> (size);
			channel.Send (response.View ());
			channel.Send ("\r\n");
		};
		expect ("220");
		channel.Send ("EHLO localhost\r\n");
		expect ("250");
		channel.Send ("AUTH LOGIN\r\n");
		expect ("334");
		login (name);
		expect ("334");
		login (password);
		expect ("235");
		channel.Send ("MAIL FROM:<" + std::string (name) + "@mail.i2p>\r\n");
		expect ("250");
		channel.Send ("RCPT TO:<" + std::string (to) + "@mail.i2p>\r\n");
		expect ("250");
		channel.Send ("DATA\r\n");
		expect ("354");
		channel.Send (draft);
		channel.Send (".\r\n");
		expect ("250");
	}
}
