/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <ctime>
#include <openssl/crypto.h>
#include "Mime.h"

namespace i2p::mail
{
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
			auto line = channel.Line ();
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
		std::string message;
		for (;;)
		{
			auto line = channel.Line ();
			if (line == ".") break;
			if (line.starts_with ('.'))
			{
				Require (line.starts_with (".."));
				line.erase (0, 1);
			}
			Require (message.size () + line.size () + 2 <= MaxMessage);
			message.append (line).append ("\r\n");
		}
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
				const auto line = channel.Line ();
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
