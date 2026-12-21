/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#include <cassert>
#include <deque>
#include <string>
#include <utility>
#include "mail/Mail.h"

namespace
{
	using namespace i2p::mail;

	// The fake tunnel never records command operands. Only count
	// framing and observe which protocol states were reached.
	struct Script
	{
		std::deque<std::string> replies;
		unsigned sends = 0;
		bool retrieved = false, submitted = false;
		void Send (std::string_view input)
		{
			++sends;
			if (input == "RETR 2\r\n") retrieved = true;
			if (input == ".\r\n") submitted = true;
		}
		std::string Line ()
		{
			if (replies.empty ()) throw Failure {};
			auto line = std::move (replies.front ());
			replies.pop_front ();
			return line;
		}
	};

	template<class Operation>
	bool Refused (Operation operation)
	{
		try { operation (); }
		catch (const Failure &) { return true; }
		return false;
	}
}

int main ()
{
	const std::string prefix = "From: local\r\nContent-Type: multipart/mixed;\r\n boundary=\"Outer\"\r\n\r\n";
	const std::string parts = "--Outer\r\nContent-Type: text/html\r\n\r\n<img src=\"http://invalid/\">\r\n"
		"--Outer\r\nContent-Disposition: attachment\r\nContent-Type: text/plain\r\n\r\nhidden\r\n"
		"--Outer\r\nContent-Type: multipart/alternative; boundary=alt\r\n\r\n"
		"--alt\r\nContent-Type: text/plain\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
		"hel=\r\nlo=20world=1B\r\n--alt--\r\n";
	auto multipart = Message::Parse (prefix + parts + "--Outer--\r\n");
	assert (multipart && multipart->body == "hello world " && multipart->from == "local");
	assert (!Message::Parse (prefix + parts));
	assert (!Message::Parse ("Content-Type: text/html\r\n\r\nhidden"));
	assert (!Message::Parse ("Content-Transfer-Encoding: base64\r\n\r\n===="));
	assert (!Message::Parse ("Content-Transfer-Encoding: quoted-printable\r\n\r\n=XX"));
	assert (!Message::Parse (std::string (MaxMessage + 1, 'x')));
	assert (!Message::Parse ("Content-Type: text/plain\r\nContent-Type: text/html\r\n\r\nhidden"));
	assert (Display ("\x1b[31mabc\xe2\x80\xae", false) == " [31mabc ");
	std::string tooMany = prefix;
	for (unsigned i = 0; i < 32; ++i) tooMany += "--Outer\r\nContent-Type: text/plain\r\n\r\ntext\r\n";
	assert (!Message::Parse (tooMany + "--Outer--\r\n"));
	auto parsed = Message::Parse (Draft ("a", "b", "Subject", ".hello\nworld"));
	assert (parsed && parsed->subject == "Subject" && parsed->body == ".hello\nworld");
	assert (Refused ([] { Draft ("a", "b@invalid", "hello", "body"); }));
	assert (Refused ([] { Draft ("a", "b", "bad\r\nCc: other", "body"); }));

	// Synthetic, non-secret protocol operands only.
	Script down {};
	assert (Refused ([&] { Read (down, "a", "x", 0); }));
	assert (Refused ([&] { Send (down, "a", "x", "b", "hello", "body"); }));
	assert (down.sends == 0);
	Script inbox { { "+OK", "+OK", "+OK", "+OK 2 300", "+OK 2 70", "+OK",
		"Subject: hi", "", "..hello", "." } };
	auto [number, item] = Read (inbox, "a", "x", 0);
	assert (number == 2 && inbox.retrieved && item.body == ".hello\n");
	Script oversized { { "+OK", "+OK", "+OK", "+OK 2 300000", "+OK 2 300000" } };
	assert (Refused ([&] { Read (oversized, "a", "x", 2); }));
	assert (!oversized.retrieved);
	Script smtp { { "220 local", "250-local", "250 AUTH LOGIN", "334", "334", "235", "250", "250", "354", "250" } };
	auto lost = smtp;
	lost.replies.pop_back ();
	Send (smtp, "a", "x", "b", "hello", "body");
	assert (smtp.submitted && smtp.replies.empty ());
	assert (Refused ([&] { Send (lost, "a", "x", "b", "hello", "body"); }));
	assert (lost.submitted && lost.sends == smtp.sends);
	Script denied { { "220", "250", "334", "334", "535" } };
	assert (Refused ([&] { Send (denied, "a", "x", "b", "hello", "body"); }));
	assert (!denied.submitted);
	return 0;
}
