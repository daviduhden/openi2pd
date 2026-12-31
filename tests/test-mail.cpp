/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#include <cassert>
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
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
	bool capa = false, stat = false, list = false, listOne = false;
	bool uidl = false, top = false, retr = false, rset = false;
	bool quit = false, dele = false;
	bool uidlOne = false, auth = false, plain = false, plainPayload = false, canceled = false, data = false,
		 blind = false, leaked = false;
	bool failPayload = false, failDot = false;
	unsigned recipients = 0, submissions = 0, headerRequests = 0;
	size_t declared = 0, payload = 0;
	void Send (std::string_view input)
	{
		++sends;
		if (input == "CAPA\r\n") capa = true;
		if (input == "STAT\r\n") stat = true;
		if (input == "LIST\r\n") list = true;
		if (input.starts_with ("LIST ")) listOne = true;
		if (input == "UIDL\r\n") uidl = true;
		if (input.starts_with ("UIDL ")) uidlOne = true;
		if (input.starts_with ("TOP "))
		{
			top = true;
			++headerRequests;
		}
		if (input == "RETR 2\r\n") retrieved = true;
		if (input.starts_with ("RETR ")) retr = true;
		if (input == "RSET\r\n") rset = true;
		if (input == "QUIT\r\n") quit = true;
		if (input.starts_with ("DELE")) dele = true;
		if (input == "AUTH LOGIN\r\n") auth = true;
		if (input == "AUTH PLAIN\r\n")
		{
			auth = true;
			plain = true;
		}
		if (input == "AGEAeA==\r\n") plainPayload = true;
		if (input == "*\r\n") canceled = true;
		if (input.starts_with ("MAIL FROM:"))
		{
			const auto size = input.find (" SIZE=");
			if (size != input.npos)
			{
				assert (input.ends_with ("\r\n"));
				input.remove_suffix (2);
				declared = ParseUnsigned (input.substr (size + 6)).value_or (0);
			}
		}
		if (input.starts_with ("RCPT TO:"))
		{
			++recipients;
			if (input == "RCPT TO:<hidden@mail.i2p>\r\n") blind = true;
		}
		if (input == "DATA\r\n") data = true;
		if (input.starts_with ("Date: "))
		{
			payload = input.size ();
			leaked = input.find ("Bcc:") != input.npos || input.find ("hidden@mail.i2p") != input.npos;
			if (failPayload) throw Failure { };
		}
		if (input == ".\r\n")
		{
			submitted = true;
			++submissions;
			if (failDot) throw Failure { };
		}
	}
	std::string Line ()
	{
		if (replies.empty ()) throw Failure { };
		auto line = std::move (replies.front ());
		replies.pop_front ();
		return line;
	}
};

Script LoggedIn (const std::vector<std::string> & caps = { })
{
	Script script;
	script.replies.push_back ("+OK");
	script.replies.push_back ("+OK");
	for (const auto & line : caps) script.replies.push_back (line);
	script.replies.push_back (".");
	script.replies.push_back ("+OK");
	script.replies.push_back ("+OK");
	return script;
}

template <class Operation> bool Refused (Operation operation)
{
	try
	{
		operation ();
	}
	catch (const Failure &)
	{
		return true;
	}
	return false;
}

template <class Operation> bool FailedWith (Reason reason, Operation operation)
{
	try
	{
		operation ();
	}
	catch (const Failure & failure)
	{
		return failure.reason == reason;
	}
	return false;
}

void MimeFixtures ()
{
	// SusiMail-style Q words, adjacent B words and a text part
	// encoded with quoted-printable. No external fixtures.
	const auto words = Message::Parse (
		"From: =?UTF-8?Q?Ren=C3=A9_Doe?= <r@mail.i2p>\r\n"
		"To: =?utf-8?B?5Lit?= <to@mail.i2p>\r\n"
		"Subject: Prefix =?UTF-8?Q?foo_?=\r\n\t=?UTF-8?B?YmFy?= tail\r\n"
		"Content-Type: text/plain; charset=\"utf-8\"\r\n"
		"Content-Transfer-Encoding: quoted-printable\r\n\r\n=C3=A9=\r\n!");
	assert (words && words->from == "Ren\xc3\xa9 Doe <r@mail.i2p>" && words->subject == "Prefix foo bar tail");
	assert (words->headers.to == "\xe4\xb8\xad <to@mail.i2p>" && words->body == "\xc3\xa9!");
	const auto latin = Message::Parse ("Subject: =?ISO-8859-1?Q?caf=E9?=\r\n"
		"Content-Type: text/plain; charset=ISO-8859-1\r\n\r\ncaf\xe9");
	assert (latin && latin->subject == "caf\xc3\xa9" && latin->body == latin->subject);
	const auto controls = Headers::Parse ("Subject: =?UTF-8?Q?=1B=0D=0A=E2=80=AE?=\r\n\r\n");
	assert (controls && controls->subject == "    ");
	const auto emptyBody = Message::Parse ("Subject: empty\r\nContent-Type: text/plain\r\n\r\n");
	assert (emptyBody && emptyBody->subject == "empty" && emptyBody->body.empty ());
	const auto emptyWire = Message::Parse ("");
	assert (emptyWire && emptyWire->body.empty ());
	assert (!Message::Parse ("Content-Type: text/plain; charset=utf-8\r\n\r\n\xc0\xaf"));
	assert (!Message::Parse ("Content-Type: text/plain; charset=us-ascii\r\n\r\n\xc3\xa9"));
	assert (!Message::Parse ("Content-Type: text/plain; charset=utf-16\r\n\r\nx"));
	assert (!Message::Parse ("Content-Transfer-Encoding: base64\r\n\r\nTR=="));
	assert (!Message::Parse ("Content-Transfer-Encoding: base64\r\n\r\nA===\r\n"));
	assert (!Message::Parse ("Content-Transfer-Encoding: base64\r\n\r\nAAA-"));
	assert (!Headers::Parse ("From : invalid\r\n\r\n"));
	assert (!Headers::Parse ("Subject: a\rb\r\n\r\n"));
	std::string folded = "Subject: start\r\n";
	for (size_t i = 1; i < MaxHeaderLines; ++i) folded += " more\r\n";
	assert (Headers::Parse (folded));
	assert (!Headers::Parse (folded + " over\r\n"));

	const auto html = Message::Parse (
		"Content-Type: text/html; charset=UTF-8\r\n\r\n"
		"<html><head><title>hidden</title><style>body{}</style></head>"
		"<body><p onclick=\"alert('x')\">A &amp; B</p><!--hidden-->"
		"<script>if (1 < 2) alert(1)</script><a href='https://invalid/'>link</a>"
		"<img alt='>' src='cid:private'><br>&#x4E2D;&#27;&#x202E;</body></html>");
	assert (html && html->htmlProjection
		&& html->body == "A & B\nlink [https://invalid/]\n\xe4\xb8\xad  ");
	assert (html->attachments.empty ());
	const auto unsafeLink = Message::Parse (
		"Content-Type: text/html\r\n\r\n<a href=\"javascript:alert(1)\">bad</a> "
		"<a href=\"http://ok.i2p/a?x=1&amp;y=2\">good</a> <A HREF='mailto:user@mail.i2p'>mail</A>");
	assert (unsafeLink && unsafeLink->body.find ("javascript:") == unsafeLink->body.npos);
	assert (unsafeLink->body.find ("[http://ok.i2p/a?x=1&amp;y=2]") != unsafeLink->body.npos);
	assert (unsafeLink->body.find ("[mailto:user@mail.i2p]") != unsafeLink->body.npos);
	assert (!Message::Parse ("Content-Type: text/html\r\n\r\n<img src=\"unfinished>"));
	assert (!Message::Parse ("Content-Type: text/html\r\n\r\ntext<script>unclosed"));
	assert (!Message::Parse ("Content-Type: text/html\r\n\r\n<object>hidden</object>"));
	const auto suppressedLink = Message::Parse (
		"Content-Type: text/html\r\n\r\n<script></a></script><p>visible</p>");
	assert (suppressedLink && suppressedLink->body == "visible"
		&& suppressedLink->body.find ('[') == suppressedLink->body.npos);
	const auto preferred = Message::Parse ("Content-Type: multipart/alternative; boundary=alt\r\n\r\n"
		"--alt\r\nContent-Type: text/html\r\n\r\n<b>html</b>\r\n"
		"--alt \t\r\nContent-Type: text/plain\r\n\r\nplain\r\n--alt-- \t\r\n");
	assert (preferred && preferred->body == "plain" && !preferred->htmlProjection);

	const auto inlineFile = Message::Parse ("Content-Type: multipart/mixed; boundary=b\r\n\r\n"
		"--b\r\nContent-Type: text/plain; name=\"secret;one.txt\"\r\nContent-Disposition: inline\r\n\r\n"
		"inert\r\n--b\r\n\r\nvisible\r\n--b--\r\n");
	assert (inlineFile && inlineFile->body == "visible" && inlineFile->attachments.size () == 1);
	assert (inlineFile->attachments[0].filename == "secret;one.txt" && inlineFile->attachments[0].data == "inert");
	const auto digest = Message::Parse ("Content-Type: multipart/digest; boundary=b\r\n\r\n"
		"--b\r\n\r\nFrom: nested\r\n\r\ninner\r\n--b--\r\n");
	assert (digest && digest->body.empty () && digest->attachments.size () == 1);
	assert (digest->attachments[0].contentType == "message/rfc822");
	const auto extended = Message::Parse ("Content-Type: application/octet-stream\r\n"
		"Content-disposition: attachment;\r\n\tfilename=\"fallback\";\r\n\tfilename*=UTF-8'en'%2F%E4%B8%AD.bin\r\n"
		"Content-Transfer-Encoding: base64\r\n\r\nAAEC\r\n");
	assert (extended && extended->body.empty () && extended->attachments.size () == 1);
	assert (extended->attachments[0].filename == "_\xe4\xb8\xad.bin");
	assert (extended->attachments[0].data == std::string ("\0\1\2", 3));
	const auto continued = Message::Parse ("Content-Type: application/octet-stream\r\n"
		"Content-Disposition: attachment;\r\n filename*0*=UTF-8''%E4%B8; filename*1*=%AD.bin\r\n"
		"Content-Transfer-Encoding: base64\r\n\r\nAAEC\r\n");
	assert (continued && continued->attachments.size () == 1);
	assert (continued->attachments[0].filename == "\xe4\xb8\xad.bin");
	assert (continued->attachments[0].data == std::string ("\0\1\2", 3));
	assert (!Message::Parse ("Content-Disposition: attachment; filename*=UTF-8''a; filename*0=b\r\n\r\nx"));
	assert (!Message::Parse ("Content-Disposition: attachment; filename*0=a; filename*2=b\r\n\r\nx"));
	assert (!Message::Parse ("Content-Disposition: attachment; filename*0=a; filename*1*=b\r\n\r\nx"));
	assert (!Message::Parse ("Content-Disposition: attachment; filename=\"unclosed\r\n\r\nx"));
	assert (!Message::Parse ("Content-Disposition: attachment; filename*=UTF-8''%ZZ\r\n\r\nx"));
	assert (!Message::Parse ("Content-Disposition: attachment; filename=a; FILENAME=b\r\n\r\nx"));
	assert (!Message::Parse ("Content-Type: text/plain; charset=UTF-8; charset=UTF-8\r\n\r\nx"));
	assert (!Message::Parse ("Content-Type: multipart/mixed; boundary=a; boundary=b\r\n\r\n--a--"));

	// ClearContent retains envelope metadata; Wipe removes all owned
	// metadata. Move operations preserve ownership without residue.
	auto owned = Message::Parse ("From: alice <alice@mail.i2p>\r\nSubject: owned\r\n"
		"Content-Type: text/plain\r\n\r\nbody");
	assert (owned && owned->reply.author == "alice");
	owned->ClearContent ();
	assert (owned->body.empty () && owned->subject == "owned" && owned->reply.author == "alice");
	owned->Wipe ();
	assert (owned->from.empty () && owned->subject.empty () && owned->headers.from.empty ()
		&& owned->headers.subject.empty () && owned->reply.author.empty ()
		&& owned->reply.visible.empty ());
	auto source = Message::Parse ("From: alice <alice@mail.i2p>\r\nSubject: move\r\n\r\npayload");
	assert (source && source->headers.subject == "move");
	Message moved (std::move (*source));
	assert (moved.subject == "move" && moved.body == "payload");
	assert (source->subject.empty () && source->body.empty () && source->headers.subject.empty ());
	Message destination;
	destination = std::move (moved);
	assert (destination.subject == "move" && destination.body == "payload");
	assert (moved.subject.empty () && moved.body.empty () && moved.headers.subject.empty ());
}

void OutgoingFixtures ()
{
	Outgoing outgoing;
	outgoing.to = "one, two@MAIL.I2P";
	outgoing.cc = "copy";
	outgoing.bcc = "hidden@mail.i2p";
	outgoing.subject = std::string (38, 's') + "\xe4\xb8\xad" + std::string (MaxSubject - 41, 'm');
	outgoing.body = ".\n..\nbody\n";
	outgoing.attachments.push_back ({ "caf\xc3\xa9;\".bin", std::string ("\0\xff\r\n.", 5) });
	outgoing.attachments.push_back ({ "empty", { } });
	const auto wire = Draft ("a", outgoing);
	assert (wire.find ("Bcc:") == wire.npos && wire.find ("hidden") == wire.npos);
	assert (wire.find ("\r\n.") == wire.npos && wire.ends_with ("\r\n"));
	assert (wire.find ("filename*=UTF-8''caf%C3%A9%3B%22.bin") != wire.npos);
	const auto parsed = Message::Parse (wire);
	assert (parsed && parsed->subject == outgoing.subject && parsed->body == outgoing.body);
	assert (parsed->headers.to == "<one@mail.i2p>, <two@mail.i2p>" && parsed->headers.cc == "<copy@mail.i2p>");
	assert (parsed->attachments.size () == 2 && parsed->attachments[1].size == 0);
	assert (parsed->attachments[0].filename == outgoing.attachments[0].filename);
	assert (parsed->attachments[0].data == outgoing.attachments[0].data);
	assert (parsed->headers.date.ends_with (" +0000") && parsed->headers.date.find (',') == 3);

	// Pass the generated wire payload through a scripted POP3
	// reply. Keep AUTH and SMTP envelope operands out of the data.
	const auto stat = "+OK 1 " + std::to_string (wire.size ());
	Script inbox { { "+OK", "+OK", "+OK", stat, stat, "+OK" } };
	std::string_view remaining = wire;
	while (!remaining.empty ())
	{
		const auto end = remaining.find ("\r\n");
		assert (end != remaining.npos && end <= MaxHeaderLine);
		inbox.replies.emplace_back (remaining.substr (0, end));
		remaining.remove_prefix (end + 2);
	}
	inbox.replies.insert (inbox.replies.end (), { ".", "+OK" });
	const auto roundTrip = Read (inbox, "one", "x", 1);
	assert (roundTrip.first == 1 && roundTrip.second.subject == outgoing.subject && roundTrip.second.body == outgoing.body);
	assert (roundTrip.second.attachments.size () == 2 && roundTrip.second.attachments[0].data == outgoing.attachments[0].data);
	assert (inbox.quit && !inbox.dele && inbox.replies.empty ());

	Script accepted { { "220-first", "220 hello", "250-local", "250-pipelining", "250-SiZe " + std::to_string (wire.size ()),
		"250 AuTh PLAIN LoGiN", "334 VXNlcm5hbWU6", "334 UGFzc3dvcmQ6", "235", "250", "250", "250",
		"250", "250", "354", "250-queued",
		"250 done", "221 bye" } };
	Send (accepted, "a", "x", outgoing);
	assert (accepted.blind && !accepted.leaked && accepted.recipients == 4 && accepted.submissions == 1);
	assert (accepted.declared == wire.size () && accepted.payload == accepted.declared);
	assert (accepted.quit && accepted.replies.empty ());
	Script plainOnly { { "220", "250-local", "250 AUTH PLAIN", "334 ", "235", "250", "250", "354",
		"250", "221" } };
	Send (plainOnly, "a", "x", "b", "s", "body");
	assert (plainOnly.plain && plainOnly.plainPayload && !plainOnly.leaked && plainOnly.recipients == 1
		&& plainOnly.submissions == 1 && plainOnly.quit);
	Script forwarding { { "220", "250-local", "250 AUTH LOGIN", "334", "334", "235", "250", "251", "252",
		"354", "250", "221" } };
	Send (forwarding, "a", "x", "b,c", "s", "body");
	assert (forwarding.recipients == 2 && forwarding.submissions == 1 && forwarding.quit);
	Script tooLarge { { "220", "250-local", "250-AUTH LOGIN", "250 SIZE " + std::to_string (wire.size () - 1) } };
	assert (FailedWith (Reason::TooLarge, [&] { Send (tooLarge, "a", "x", outgoing); }));
	assert (!tooLarge.auth && tooLarge.sends == 1);

	// SusiMail permits an empty body and an empty subject (displayed
	// as its placeholder by readers); keep valid empty fields on wire.
	Outgoing blank;
	blank.to = "b";
	const auto blankWire = Draft ("a", blank);
	assert (blankWire.find ("\r\nSubject:\r\nMIME-Version: 1.0\r\n") != blankWire.npos);
	const auto blankParsed = Message::Parse (blankWire);
	assert (blankParsed && blankParsed->subject.empty () && blankParsed->body.empty ()
		&& blankParsed->headers.to == "<b@mail.i2p>");
	blank.attachments.push_back ({ "empty", { } });
	const auto attachedBlank = Draft ("a", blank);
	const auto attachedBlankParsed = Message::Parse (attachedBlank);
	assert (attachedBlankParsed && attachedBlankParsed->subject.empty ()
		&& attachedBlankParsed->body.empty () && attachedBlankParsed->attachments.size () == 1);
	assert (attachedBlankParsed->attachments[0].filename == "empty"
		&& attachedBlankParsed->attachments[0].data.empty ());
	Script blankAccepted { { "220", "250-local", "250 AUTH LOGIN", "334", "334", "235", "250", "250",
		"354", "250", "221" } };
	Send (blankAccepted, "a", "x", "b", "", "");
	assert (blankAccepted.submissions == 1 && blankAccepted.payload > 0 && blankAccepted.quit);

	outgoing.to.clear ();
	outgoing.cc.clear ();
	const auto blindOnly = Draft ("a", outgoing);
	assert (blindOnly.find ("hidden") == blindOnly.npos && blindOnly.find ("Bcc:") == blindOnly.npos);
	Script untouched;
	auto invalid = [&] { Send (untouched, "a", "x", outgoing); };
	for (const auto * bad : { "HIDDEN", "b,", "b,,c", "one@other.i2p", "one@mail.i2p.invalid", "b\r\nRCPT TO:<c>" })
	{
		outgoing.to = bad;
		assert (FailedWith (Reason::InvalidInput, invalid));
	}
	outgoing.to.clear ();
	for (size_t i = 0; i < MaxRecipients; ++i) outgoing.to += (i ? ",u" : "u") + std::to_string (i);
	assert (FailedWith (Reason::TooLarge, invalid));
	outgoing.bcc.clear ();
	assert (Message::Parse (Draft ("a", outgoing)));
	outgoing.attachments[0].filename = "../name";
	assert (FailedWith (Reason::InvalidInput, invalid));
	outgoing.attachments[0].filename = "x\r\nBcc: hidden";
	assert (FailedWith (Reason::InvalidInput, invalid));
	outgoing.attachments[0].filename = "x";
	outgoing.attachments[0].data.assign (MaxOutgoingBytes, 'x');
	assert (Message::Parse (Draft ("a", outgoing)));
	outgoing.attachments[1].data = "x";
	assert (FailedWith (Reason::TooLarge, invalid));
	outgoing.attachments.assign (MaxEnclosures, Enclosure { "file", "x" });
	assert (Message::Parse (Draft ("a", outgoing)));
	outgoing.attachments.push_back ({ "excess", "x" });
	assert (FailedWith (Reason::TooLarge, invalid));
	outgoing.attachments.clear ();
	outgoing.subject += "x";
	assert (FailedWith (Reason::TooLarge, invalid));
	outgoing.subject = "\xc0\xaf";
	assert (FailedWith (Reason::InvalidInput, invalid));
	assert (!untouched.sends);
}

void SmtpFailures ()
{
	auto submit = [] (Script & script) { Send (script, "a", "x", "b", "s", "body"); };
	auto beforeAuth = [&] (std::deque<std::string> replies, Reason reason)
	{
		Script script { std::move (replies) };
		assert (FailedWith (reason, [&] { submit (script); }));
		assert (!script.auth && script.sends <= 1 && !script.data);
	};
	beforeAuth ({ "220", "250-local", "250 AUTH XLOGIN" }, Reason::Unsupported);
	beforeAuth ({ "220", "250-local", "250 AUTH=LOGIN" }, Reason::Unsupported);
	beforeAuth ({ "220", "250 AUTH LOGIN" }, Reason::Unsupported);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "550 denied" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250 SIZE 10 20" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250-SIZE 10", "250 size 11" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250 AUTH LOGIN" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250 SIZE -1" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250 SIZE=1" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250 SIZE\t1" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN", "250 SIZE 184467440737095516160" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250-AUTH LOGIN" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250 AUTH LOGIN\x1b" }, Reason::Protocol);
	beforeAuth ({ "220", "250-local", "250!AUTH LOGIN" }, Reason::Protocol);
	beforeAuth ({ "220", "250-" + std::string (507, 'a'), "250 AUTH LOGIN" }, Reason::Protocol);
	std::deque<std::string> longReply { "220", "250-local" };
	for (size_t i = 0; i < 31; ++i) longReply.emplace_back ("250-other");
	longReply.emplace_back ("250 AUTH LOGIN");
	beforeAuth (std::move (longReply), Reason::Protocol);

	for (const auto * bad : { "334 invalid", "334 AAA=BBBB", "334 TR==", "334-TQ==", "334 TQ== ", "334 T\tQ==" })
		for (bool first : { true, false })
		{
			Script canceled { { "220", "250-local", "250 AUTH LOGIN" } };
			if (!first) canceled.replies.emplace_back ("334 ");
			canceled.replies.emplace_back (bad);
			assert (FailedWith (Reason::Protocol, [&] { submit (canceled); }));
			// EHLO, AUTH, optional first response and CRLF, and '*'.
			assert (canceled.sends == (first ? 3u : 5u) && canceled.canceled && !canceled.data);
		}

	Script partial { { "220", "250-local", "250 AUTH LOGIN", "334", "334", "235", "250", "250", "550" } };
	assert (FailedWith (Reason::Recipient, [&] { Send (partial, "a", "x", "b,c", "s", "body"); }));
	assert (partial.recipients == 2 && !partial.data && !partial.submitted);
	Script ready { { "220", "250-local", "250-SIZE 0", "250 AUTH LOGIN", "334", "334", "235", "250", "250", "354" } };
	auto largeServer = ready;
	largeServer.replies[2] = "250-SIZE 4294967296";
	largeServer.replies.insert (largeServer.replies.end (), { "250", "221" });
	submit (largeServer);
	assert (largeServer.submissions == 1 && largeServer.declared == largeServer.payload && largeServer.quit);
	auto rejected = ready;
	rejected.replies.back () = "554 refused";
	assert (FailedWith (Reason::Rejected, [&] { submit (rejected); }));
	assert (rejected.data && !rejected.submitted && !rejected.payload);
	for (const auto * reply : { "450 queue full", "550 rejected" })
	{
		auto script = ready;
		script.replies.emplace_back (reply);
		try
		{
			submit (script);
			assert (false);
		}
		catch (const Failure & failure)
		{
			assert (failure.reason == Reason::Rejected);
			assert (failure.Temporary () == (reply[0] == '4'));
			assert (failure.Permanent () == (reply[0] == '5'));
		}
		assert (script.submissions == 1 && script.payload == script.declared);
	}
	for (const auto * reply : { "250-truncated", "250!broken", "334", "25", "550-invalid", "460", "499", "599 bad" })
	{
		auto script = ready;
		script.replies.emplace_back (reply);
		assert (FailedWith (Reason::DeliveryUnknown, [&] { submit (script); }));
		assert (script.submissions == 1 && !script.quit);
	}
	auto lostPayload = ready;
	lostPayload.failPayload = true;
	assert (FailedWith (Reason::DeliveryUnknown, [&] { submit (lostPayload); }));
	assert (lostPayload.data && lostPayload.payload && !lostPayload.submitted);
	auto lostDot = ready;
	lostDot.failDot = true;
	assert (FailedWith (Reason::DeliveryUnknown, [&] { submit (lostDot); }));
	assert (lostDot.submissions == 1 && !lostDot.quit);
	ready.replies[2] = "250-SIZE";
	ready.replies.emplace_back ("250 accepted");
	ready.replies.emplace_back ("500 failed to quit");
	submit (ready);
	assert (ready.submissions == 1 && ready.declared == ready.payload && ready.quit && ready.replies.empty ());
}

void LegacyMailbox ()
{
	// RFC 2449 section 5. A rejected CAPA leaves the optional
	// commands unknown. Probe on use after authentication only.
	Script scan { { "+OK", "-ERR no CAPA", "+OK", "+OK", "+OK 1 20", "+OK", "1 20", ".",
		"+OK", "1 id", ".", "+OK", "Subject: x", "", ".", "+OK" } };
	const auto list = ListMailbox (scan, "a", "x");
	assert (list.capabilities.uidl && list.capabilities.top && !list.capabilities.pipelining);
	assert (scan.capa && scan.uidl && scan.headerRequests == 1 && !scan.retr && scan.quit && !scan.dele);
	assert (scan.replies.empty () && list.messages.size () == 1 && list.messages.front ().uid == "id");
	const auto & selected = list.messages.front ();
	Script read { { "+OK", "-ERR", "+OK", "+OK", "+OK 1 20", "+OK 1 id", "+OK 1 20", "+OK",
		"Subject: x", "", "body", ".", "+OK" } };
	assert (Read (read, "a", "x", selected).second.body == "body\n");
	assert (read.uidlOne && read.listOne && read.retr && read.quit && !read.dele && read.replies.empty ());
	for (const auto * reply : { "-ERR", "+OK 1 different", "+OK 2 id", "+OK 1 id extra" })
	{
		Script stale { { "+OK", "-ERR", "+OK", "+OK", "+OK 1 20", reply } };
		assert (FailedWith (Reason::Stale, [&] { (void)Read (stale, "a", "x", selected); }));
		assert (stale.uidlOne && !stale.listOne && !stale.retr && !stale.dele && stale.replies.empty ());
	}
	Script noExtensions { { "+OK", "-ERR", "+OK", "+OK", "+OK 2 40", "+OK", "1 20", "2 20", ".",
		"-ERR no UIDL", "-ERR no TOP", "+OK 1 20", "+OK", "Subject: a", "", "body", ".",
		"+OK 2 20", "+OK", "Subject: b", "", "body", ".", "+OK" } };
	const auto fallback = ListMailbox (noExtensions, "a", "x", true, &list);
	assert (!fallback.capabilities.uidl && !fallback.capabilities.top && fallback.messages.size () == 2);
	assert (fallback.messages.front ().uid.empty () && fallback.messages.front ().headers.subject == "a");
	assert (fallback.messages.back ().headers.subject == "b" && noExtensions.retrieved && noExtensions.uidl);
	assert (noExtensions.headerRequests == 1 && noExtensions.quit && noExtensions.replies.empty ());
	Script basic { { "+OK", "-ERR", "+OK", "+OK", "+OK 1 20", "+OK", "1 20", ".", "-ERR", "+OK" } };
	const auto metadata = ListMailbox (basic, "a", "x", false);
	assert (!metadata.capabilities.uidl && !metadata.capabilities.top && !basic.top && !basic.retr);
	assert (basic.uidl && basic.quit && basic.replies.empty ());
	for (const std::string & bad : std::vector<std::string> { "+BAD", "-ERR \x1b", "-ERR " + std::string (506, 'x') })
	{
		Script capa { { "+OK", bad } };
		assert (FailedWith (Reason::Protocol, [&] { (void)ListMailbox (capa, "a", "x"); }));
		assert (capa.capa && capa.sends == 1 && !capa.uidl && !capa.top);
		Script malformed { { "+OK", "-ERR", "+OK", "+OK", "+OK 1 20", "+OK", "1 20", ".", bad } };
		assert (FailedWith (Reason::Protocol, [&] { (void)ListMailbox (malformed, "a", "x"); }));
		assert (malformed.uidl && !malformed.top && !malformed.retr && !malformed.quit);
		Script brokenTop { { "+OK", "-ERR", "+OK", "+OK", "+OK 1 20", "+OK", "1 20", ".", "-ERR", bad } };
		assert (FailedWith (Reason::Protocol, [&] { (void)ListMailbox (brokenTop, "a", "x"); }));
		assert (brokenTop.top && !brokenTop.listOne && !brokenTop.retr && !brokenTop.quit);
	}
	Script missingSeparator { { "+OK", "-ERR", "+OK", "+OK", "+OK 1 20", "+OK", "1 20", ".",
		"-ERR", "+OK", "Subject: x", ".", "+OK" } };
	assert (FailedWith (Reason::Protocol, [&] { (void)ListMailbox (missingSeparator, "a", "x"); }));
	assert (missingSeparator.top && !missingSeparator.retr && !missingSeparator.quit);
	Script loginFailure { { "+OK", "-ERR", "+OK", "-ERR" } };
	assert (FailedWith (Reason::Authentication, [&] { (void)ListMailbox (loginFailure, "a", "x"); }));
	assert (!loginFailure.stat && !loginFailure.uidl && !loginFailure.top && !loginFailure.retr);
}

void IncrementalFixtures ()
{
	// UIDLs follow the maildrop. An old number cannot identify
	// the same message after another client changes the inbox.
	Script first = LoggedIn ({ "UIDL", "TOP" });
	first.replies.insert (first.replies.end (), { "+OK 2 40", "+OK", "1 20", "2 20", ".", "+OK", "1 a", "2 b",
		".", "+OK", "Subject: x", "", ".", "+OK" });
	const auto previous = ListMailbox (first, "a", "x", true, nullptr, 1);
	assert (previous.account == "a" && previous.messages.size () == 2 && first.headerRequests == 1);
	assert (!previous.messages[0].hasHeaders && previous.messages[1].hasHeaders && first.replies.empty ());
	Script next = LoggedIn ({ "UIDL", "TOP" });
	next.replies.insert (next.replies.end (), { "+OK 2 40", "+OK", "1 20", "2 20", ".", "+OK", "1 b", "2 c", ".",
		"+OK", "Subject: y", "", ".", "+OK" });
	const auto current = ListMailbox (next, "a", "x", true, &previous);
	assert (current.messages.size () == 2 && current.messages[0].number == 1 && current.messages[0].uid == "b");
	assert (current.messages[0].headers.subject == "x" && current.messages[1].headers.subject == "y");
	assert (next.headerRequests == 1 && next.replies.empty () && !next.dele);

	Script other = LoggedIn ({ "UIDL", "TOP" });
	other.replies.insert (other.replies.end (), { "+OK 1 20", "+OK", "1 20", ".", "+OK", "1 b", ".", "+OK",
		"Subject: other", "", ".", "+OK" });
	const auto separate = ListMailbox (other, "different", "x", true, &current);
	assert (separate.messages[0].headers.subject == "other" && other.headerRequests == 1);
	Script changed = LoggedIn ({ "UIDL", "TOP" });
	changed.replies.insert (changed.replies.end (), { "+OK 1 21", "+OK", "1 21", ".", "+OK", "1 b", ".", "+OK",
		"Subject: z", "", ".", "+OK" });
	const auto refreshed = ListMailbox (changed, "a", "x", true, &current);
	assert (refreshed.messages[0].headers.subject == "z" && changed.headerRequests == 1);
	Script malformed = LoggedIn ({ "TOP" });
	malformed.replies.insert (malformed.replies.end (), { "+OK 2 40", "+OK", "1 20", "2 20", ".",
		"+OK", "no colon", "", ".", "+OK", "Subject: y", "", ".", "+OK" });
	const auto partial = ListMailbox (malformed, "a", "x");
	assert (partial.messages.size () == 2 && !partial.messages[0].hasHeaders && partial.messages[1].hasHeaders);
	assert (partial.messages[1].headers.subject == "y" && malformed.quit && !malformed.retr);
	Script large = LoggedIn ({ "TOP" });
	large.replies.insert (large.replies.end (), { "+OK 1 262145", "+OK", "1 262145", ".", "+OK" });
	const auto oversized = ListMailbox (large, "a", "x");
	assert (oversized.messages[0].size == MaxMessage + 1 && !oversized.messages[0].hasHeaders);
	assert (!large.top && !large.retr && large.quit && !large.dele);
	Script totals = LoggedIn ();
	totals.replies.insert (totals.replies.end (), { "+OK 1 20", "+OK", "1 21", "." });
	assert (FailedWith (Reason::Protocol, [&] { (void)ListMailbox (totals, "a", "x", false); }));
	assert (!totals.retr && !totals.dele);

	const auto & selected = current.messages[0];
	Script read = LoggedIn ({ "UIDL" });
	read.replies.insert (read.replies.end (), { "+OK 2 40", "+OK 1 b", "+OK 1 20", "+OK",
		"Subject: x", "", "body", ".", "+OK" });
	auto [ordinal, message] = Read (read, "a", "x", selected);
	assert (ordinal == 1 && message.subject == "x" && message.body == "body\n");
	assert (read.uidlOne && read.listOne && read.retr && !read.dele && read.quit && read.replies.empty ());
	Script stale = LoggedIn ({ "UIDL" });
	stale.replies.insert (stale.replies.end (), { "+OK 2 40", "+OK 2 c" });
	assert (FailedWith (Reason::Stale, [&] { (void)Read (stale, "a", "x", previous.messages[1]); }));
	assert (stale.uidlOne && !stale.listOne && !stale.retr);
	for (const auto * size : { "21", "0", "262145" })
	{
		Script resized = LoggedIn ({ "UIDL" });
		const auto changedSize = "+OK 1 " + std::string (size);
		resized.replies.insert (resized.replies.end (), { changedSize, "+OK 1 b", changedSize });
		assert (FailedWith (Reason::Stale, [&] { (void)Read (resized, "a", "x", selected); }));
		assert (resized.uidlOne && resized.listOne && !resized.retr);
	}
	Script noUidl = LoggedIn ();
	assert (FailedWith (Reason::Stale, [&] { (void)Read (noUidl, "a", "x", selected); }));
	assert (!noUidl.uidlOne && !noUidl.retr);
	Script unused;
	assert (FailedWith (Reason::Stale, [&] { (void)Read (unused, "wrong", "x", selected); }));
	assert (FailedWith (Reason::Stale, [&] { (void)Read (unused, "a", "x", oversized.messages[0]); }));
	assert (!unused.sends);

	// A zero-octet message has a valid UIDL and size. Numeric and
	// selection reads both return an empty message without DELE.
	Script emptyNumeric { { "+OK", "+OK", "+OK", "+OK 1 0", "+OK 1 0", "+OK", ".", "+OK" } };
	const auto numericEmpty = Read (emptyNumeric, "a", "x", 0);
	assert (numericEmpty.first == 1 && numericEmpty.second.body.empty ());
	assert (emptyNumeric.stat && emptyNumeric.listOne && emptyNumeric.retr
		&& emptyNumeric.quit && !emptyNumeric.dele && emptyNumeric.replies.empty ());
	Summary zero;
	zero.account = "a";
	zero.number = 1;
	zero.size = 0;
	zero.uid = "empty";
	Script emptySelected = LoggedIn ({ "UIDL" });
	emptySelected.replies.insert (emptySelected.replies.end (),
		{ "+OK 1 0", "+OK 1 empty", "+OK 1 0", "+OK", ".", "+OK" });
	const auto selectedEmpty = Read (emptySelected, "a", "x", zero);
	assert (selectedEmpty.first == 1 && selectedEmpty.second.body.empty ());
	assert (emptySelected.uidlOne && emptySelected.listOne && emptySelected.retr
		&& emptySelected.quit && !emptySelected.dele && emptySelected.replies.empty ());
	Script grownSelected = LoggedIn ({ "UIDL" });
	grownSelected.replies.insert (grownSelected.replies.end (), { "+OK 1 1", "+OK 1 empty", "+OK 1 1" });
	assert (FailedWith (Reason::Stale, [&] { (void)Read (grownSelected, "a", "x", zero); }));
	assert (grownSelected.uidlOne && grownSelected.listOne && !grownSelected.retr);

	Script empty { { "+OK", "+OK", "+OK", "+OK 0 0", "+OK" } };
	assert (!Read (empty, "a", "x", 0).first && empty.quit && !empty.retr);
	for (const auto * stat : { "+OK 1 19", "+OK 1 21", "+OK 2 19" })
	{
		Script inconsistent { { "+OK", "+OK", "+OK", stat, "+OK 1 20" } };
		assert (FailedWith (Reason::Protocol, [&] { (void)Read (inconsistent, "a", "x", 1); }));
		assert (inconsistent.listOne && !inconsistent.retr && inconsistent.replies.empty ());
	}
	Script oversizedPage = LoggedIn ({ "UIDL" });
	Pop3Session page (oversizedPage);
	page.Login ("a", "x");
	const std::vector<Summary> rows (MaxPageHeaders + 1);
	assert (FailedWith (Reason::InvalidInput, [&] { (void)page.HeaderPage (rows); }));
	assert (!oversizedPage.stat && !oversizedPage.top && !oversizedPage.retr);
	Script tooMany { { "+OK", "+OK", "+OK", "+OK 1025 1" } };
	assert (FailedWith (Reason::TooLarge, [&] { (void)Read (tooMany, "a", "x", 0); }));
	assert (!tooMany.listOne && !tooMany.retr);
	Script shortMessage { { "+OK", "+OK", "+OK", "+OK 1 21", "+OK 1 21", "+OK", "Subject: x", "", "body", "." } };
	assert (FailedWith (Reason::Protocol, [&] { (void)Read (shortMessage, "a", "x", 1); }));
	Script longMessage { { "+OK", "+OK", "+OK", "+OK 1 19", "+OK 1 19", "+OK", "Subject: x", "", "body", "." } };
	assert (FailedWith (Reason::TooLarge, [&] { (void)Read (longMessage, "a", "x", 1); }));
	Script badTop = LoggedIn ({ "TOP" });
	badTop.replies.insert (badTop.replies.end (), { "+OK", "From: x", "", "unexpected body", "." });
	Pop3Session session (badTop);
	assert (Refused ([&] { (void)session.Stat (); }) && !badTop.stat);
	session.Login ("a", "x");
	assert (Refused ([&] { session.Login ("a", "x"); }));
	assert (Refused ([&] { (void)session.FetchHeaders (1); }) && !badTop.retr);
}
}

int main ()
{
	using namespace i2p::mail;
	MimeFixtures ();
	OutgoingFixtures ();
	SmtpFailures ();
	LegacyMailbox ();
	IncrementalFixtures ();
	const std::string prefix = "From: local\r\nContent-Type: multipart/mixed;\r\n boundary=\"Outer\"\r\n\r\n";
	const std::string parts = "--Outer\r\nContent-Type: text/html\r\n\r\n<img src=\"http://invalid/\">\r\n"
							  "--Outer\r\nContent-Disposition: attachment\r\nContent-Type: text/plain\r\n\r\nhidden\r\n"
							  "--Outer\r\nContent-Type: multipart/alternative; boundary=alt\r\n\r\n"
							  "--alt\r\nContent-Type: text/plain\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
							  "hel=\r\nlo=20world=1B\r\n--alt--\r\n";
	auto multipart = Message::Parse (prefix + parts + "--Outer--\r\n");
	assert (multipart && multipart->body == "hello world " && multipart->from == "local");
	assert (multipart->headers.from == "local" && multipart->headers.contentType == "multipart/mixed");
	assert (multipart->body.find ("img") == std::string::npos);
	assert (!multipart->htmlProjection && multipart->attachments.size () == 1);
	assert (multipart->attachments[0].contentType == "text/plain");
	assert (multipart->attachments[0].size == 6 && multipart->attachments[0].data == "hidden");
	assert (!Message::Parse (prefix + parts));
	assert (!Message::Parse ("Content-Type: text/html\r\n\r\n<script>hidden</script>"));
	assert (!Message::Parse ("Content-Transfer-Encoding: base64\r\n\r\n===="));
	assert (!Message::Parse ("Content-Transfer-Encoding: quoted-printable\r\n\r\n=XX"));
	assert (!Message::Parse (std::string (MaxMessage + 1, 'x')));
	assert (!Message::Parse ("Content-Type: text/plain\r\nContent-Type: text/html\r\n\r\nhidden"));
	assert (!Message::Parse ("Content-Disposition: attachment\r\nContent-Disposition: inline\r\n\r\nhidden"));
	assert (Display ("\x1b[31mabc\xe2\x80\xae", false) == " [31mabc ");
	std::string tooMany = prefix;
	for (unsigned i = 0; i < 32; ++i) tooMany += "--Outer\r\nContent-Type: text/plain\r\n\r\ntext\r\n";
	assert (!Message::Parse (tooMany + "--Outer--\r\n"));
	auto parsed = Message::Parse (Draft ("a", "b", "Subject", ".hello\nworld"));
	assert (parsed && parsed->subject == "Subject" && parsed->body == ".hello\nworld");
	assert (Refused ([] { Draft ("a", "b@invalid", "hello", "body"); }));
	assert (Refused ([] { Draft ("a", "b", "bad\r\nCc: other", "body"); }));

	// Bounded header metadata, folding, duplicates and control scrubbing.
	const std::string headerBlock = "Date: Sat, 26 Dec 2026 12:00:00 +0000\r\n"
									"From: Alice <alice@mail.i2p>\r\n"
									"To: Bob <bob@mail.i2p>\r\n"
									"Cc: Carol <carol@mail.i2p>\r\n"
									"Reply-To: Alice <alice@mail.i2p>\r\n"
									"Message-ID: <abc@mail.i2p>\r\n"
									"Subject: part one\r\n part two\r\n\tpart three\r\n"
									"Content-Type: text/plain; charset=UTF-8\r\n"
									"X-Ignored: value\r\n\r\n";
	auto headers = Headers::Parse (headerBlock);
	assert (headers);
	assert (headers->date == "Sat, 26 Dec 2026 12:00:00 +0000");
	assert (headers->from == "Alice <alice@mail.i2p>");
	assert (headers->to == "Bob <bob@mail.i2p>");
	assert (headers->cc == "Carol <carol@mail.i2p>");
	assert (headers->replyTo == "Alice <alice@mail.i2p>");
	assert (headers->messageId == "<abc@mail.i2p>");
	assert (headers->subject == "part one part two part three");
	assert (headers->contentType == "text/plain");
	auto headerOnly = Headers::Parse ("From: a\r\nSubject: b\r\n");
	assert (headerOnly && headerOnly->from == "a" && headerOnly->subject == "b");
	assert (!Headers::Parse (""));
	assert (!Headers::Parse ("From: a"));
	assert (!Headers::Parse ("\r\n\r\n"));
	assert (!Headers::Parse (": value\r\n\r\n"));
	assert (!Headers::Parse ("NoColon\r\n\r\n"));
	assert (!Headers::Parse ("From: a\r\nFrom: b\r\n\r\n"));
	assert (!Headers::Parse ("Content-Type: text/plain\r\nContent-Type: text/html\r\n\r\n"));
	assert (!Headers::Parse ("Content-Disposition: attachment\r\nContent-Disposition: inline\r\n\r\n"));
	assert (!Headers::Parse ("Content-Transfer-Encoding: base64\r\nContent-Transfer-Encoding: 7bit\r\n\r\n"));
	std::string withNul = "From: a\r\n\r\n";
	withNul.push_back ('\0');
	assert (!Headers::Parse (withNul));
	auto escaped = Headers::Parse ("Subject: \x1b[31mred\xe2\x80\xae\r\nFrom: a\x1b[2Jb\r\n\r\n");
	assert (escaped && escaped->subject == " [31mred " && escaped->from == "a [2Jb");
	assert (!Headers::Parse ("Subject: hi\nBcc: evil\r\nFrom: a\r\n\r\n"));
	std::string clampedText = "Subject: " + std::string (900, 'a') + "\r\n " + std::string (900, 'b') + "\r\n\r\n";
	auto clamped = Headers::Parse (clampedText);
	assert (clamped && clamped->subject.size () == MaxHeaderValue);
	assert (Headers::Parse ("Subject: " + std::string (989, 'x') + "\r\n\r\n"));
	assert (!Headers::Parse ("Subject: " + std::string (990, 'x') + "\r\n\r\n"));
	std::string hundred;
	for (unsigned i = 0; i < MaxHeaderLines; ++i) hundred += "X-" + std::to_string (i) + ": v\r\n";
	hundred += "\r\n";
	assert (Headers::Parse (hundred));
	assert (!Headers::Parse ("X-Extra: v\r\n" + hundred));
	std::string oversizedHeader = "Subject: x\r\n";
	for (unsigned i = 0; i < 20; ++i) oversizedHeader += " " + std::string (900, 'y') + "\r\n";
	oversizedHeader += "\r\n";
	assert (oversizedHeader.size () > MaxHeaderBlock);
	assert (!Headers::Parse (oversizedHeader));

	// Attachment labels never authorize paths. Bytes stay opaque.
	const std::string withAttachments = "From: sender\r\n"
										"Content-Type: multipart/mixed; boundary=Attach\r\n\r\n"
										"--Attach\r\n"
										"Content-Type: text/plain\r\n\r\n"
										"visible\r\n"
										"--Attach\r\n"
										"Content-Disposition: attachment; filename=\"../../secret.txt\"\r\n"
										"Content-Type: text/plain; name=ignored.txt\r\n"
										"Content-Transfer-Encoding: base64\r\n\r\n"
										"aGk=\r\n"
										"--Attach\r\n"
										"Content-Type: application/octet-stream; name=\"other.bin\"\r\n"
										"Content-Transfer-Encoding: quoted-printable\r\n\r\n"
										"h=69\r\n"
										"--Attach--\r\n";
	auto attached = Message::Parse (withAttachments);
	assert (attached && attached->from == "sender" && attached->body == "visible");
	assert (attached->attachments.size () == 2);
	assert (attached->attachments[0].filename == ".._.._secret.txt");
	assert (attached->attachments[0].contentType == "text/plain");
	assert (attached->attachments[0].size == 2 && attached->attachments[0].data == "hi");
	assert (attached->attachments[1].filename == "other.bin");
	assert (attached->attachments[1].contentType == "application/octet-stream");
	assert (attached->attachments[1].size == 2 && attached->attachments[1].data == "hi");
	std::string longName (200, 'a');
	const std::string longAttachment = "Content-Type: multipart/mixed; boundary=L\r\n\r\n"
									   "--L\r\nContent-Type: text/plain\r\n\r\nbody\r\n"
									   "--L\r\nContent-Disposition: attachment; filename=\""
		+ longName
		+ "\"\r\n"
		  "Content-Type: text/plain\r\n\r\nx\r\n"
		  "--L--\r\n";
	auto longParsed = Message::Parse (longAttachment);
	assert (longParsed && longParsed->attachments.size () == 1);
	assert (longParsed->attachments[0].filename.size () == MaxFilename);
	const std::string badAttachment
		= "Content-Type: multipart/mixed; boundary=Bad\r\n\r\n"
		  "--Bad\r\nContent-Type: text/plain\r\n\r\nbody\r\n"
		  "--Bad\r\nContent-Disposition: attachment\r\nContent-Transfer-Encoding: base64\r\n\r\n====\r\n"
		  "--Bad--\r\n";
	assert (!Message::Parse (badAttachment));

	// Synthetic, non-secret protocol operands only.
	Script down { };
	assert (Refused ([&] { Read (down, "a", "x", 0); }));
	assert (Refused ([&] { Send (down, "a", "x", "b", "hello", "body"); }));
	assert (down.sends == 0);
	Script inbox { { "+OK", "+OK", "+OK", "+OK 2 300", "+OK 2 23", "+OK", "Subject: hi", "", "..hello", ".", "+OK" } };
	auto [number, item] = Read (inbox, "a", "x", 0);
	assert (number == 2 && inbox.retrieved && item.body == ".hello\n");
	assert (!inbox.capa && inbox.stat && inbox.listOne && inbox.retr && inbox.quit && !inbox.dele);
	Script oversized { { "+OK", "+OK", "+OK", "+OK 2 300000", "+OK 2 300000" } };
	assert (Refused ([&] { Read (oversized, "a", "x", 2); }));
	assert (!oversized.retrieved && !oversized.retr);
	Script smtp { { "220 local", "250-local", "250 AUTH LOGIN", "334", "334", "235", "250", "250", "354", "250" } };
	auto lost = smtp;
	lost.replies.pop_back ();
	Send (smtp, "a", "x", "b", "hello", "body");
	assert (smtp.submitted && smtp.quit && smtp.replies.empty ());
	assert (FailedWith (Reason::DeliveryUnknown, [&] { Send (lost, "a", "x", "b", "hello", "body"); }));
	assert (lost.submissions == 1 && !lost.quit && lost.sends + 1 == smtp.sends);
	Script denied { { "220", "250-local", "250 AUTH LOGIN", "334", "334", "535" } };
	assert (FailedWith (Reason::Authentication, [&] { Send (denied, "a", "x", "b", "hello", "body"); }));
	assert (denied.auth && !denied.submitted && !denied.data);

	// POP3 session login, optional CAPA parsing and credential bounds.
	Script fullCaps = LoggedIn ({ "PIPELINING", "UIDL", "TOP", "IMPLEMENTATION demo", "SASL PLAIN" });
	fullCaps.replies.front () = "+OK " + std::string (506, 'a');
	Pop3Session fullCapsSession (fullCaps);
	fullCapsSession.Login ("a", "x");
	auto allCaps = fullCapsSession.Caps ();
	assert (allCaps.pipelining && allCaps.uidl && allCaps.top && fullCaps.capa && fullCaps.replies.empty ());
	Script lowerCaps = LoggedIn ({ "uidl", "Top" });
	Pop3Session lowerCapsSession (lowerCaps);
	lowerCapsSession.Login ("a", "x");
	assert (lowerCapsSession.Caps ().uidl && lowerCapsSession.Caps ().top);
	assert (!lowerCapsSession.Caps ().pipelining);
	Script capaDenied { { "+OK", "-ERR unsupported", "+OK", "+OK" } };
	Pop3Session capaDeniedSession (capaDenied);
	capaDeniedSession.Login ("a", "x");
	auto deniedCaps = capaDeniedSession.Caps ();
	assert (!deniedCaps.pipelining && !deniedCaps.uidl && !deniedCaps.top);
	assert (capaDenied.capa && capaDenied.replies.empty ());
	Script emptyCaps = LoggedIn ();
	Pop3Session emptyCapsSession (emptyCaps);
	emptyCapsSession.Login ("a", "x");
	auto noCaps = emptyCapsSession.Caps ();
	assert (!noCaps.pipelining && !noCaps.uidl && !noCaps.top);
	Script unprobed { { "+OK", "+OK", "+OK" } };
	Pop3Session unprobedSession (unprobed);
	unprobedSession.Login ("a", "x", false);
	auto unprobedCaps = unprobedSession.Caps ();
	assert (!unprobedCaps.pipelining && !unprobedCaps.uidl && !unprobedCaps.top && !unprobed.capa);
	auto BadCapa = [&] (const std::vector<std::string> & caps)
	{
		Script script = LoggedIn (caps);
		Pop3Session session (script);
		return Refused ([&] { session.Login ("a", "x"); });
	};
	assert (BadCapa ({ "TOP", "top" }));
	assert (BadCapa ({ "TOP 1" }));
	assert (BadCapa ({ "uidl disabled" }));
	assert (BadCapa ({ "PIPELINING " }));
	assert (BadCapa ({ "TOP\x1b" }));
	assert (BadCapa ({ std::string (MaxCapabilityLine + 1, 'A') }));
	assert (BadCapa ({ " TOKEN" }));
	std::vector<std::string> tooManyCaps;
	for (unsigned i = 0; i <= MaxCapabilities; ++i) tooManyCaps.push_back ("CAP" + std::to_string (i));
	assert (BadCapa (tooManyCaps));
	Script badCapaStatus { { "+OK", "+BAD" } };
	Pop3Session badCapaStatusSession (badCapaStatus);
	assert (Refused ([&] { badCapaStatusSession.Login ("a", "x"); }));
	Script truncatedCapa { { "+OK", "+OK" } };
	Pop3Session truncatedCapaSession (truncatedCapa);
	assert (Refused ([&] { truncatedCapaSession.Login ("a", "x"); }));
	Script invalidCredentials { };
	Pop3Session invalidCredentialSession (invalidCredentials);
	assert (Refused ([&] { invalidCredentialSession.Login ("a", ""); }));
	assert (Refused ([&] { invalidCredentialSession.Login (".a", "x"); }));
	assert (invalidCredentials.sends == 0);
	Script greetingDenied { { "-ERR busy" } };
	Pop3Session greetingDeniedSession (greetingDenied);
	assert (Refused ([&] { greetingDeniedSession.Login ("a", "x"); }));
	assert (greetingDenied.sends == 0 && !greetingDenied.capa);
	Script greetingTooLong { { "+OK " + std::string (507, 'a') } };
	assert (FailedWith (Reason::Protocol, [&] { (void)ListMailbox (greetingTooLong, "a", "x"); }));
	assert (!greetingTooLong.sends);
	Script userDenied { { "+OK", "+OK", ".", "-ERR no" } };
	Pop3Session userDeniedSession (userDenied);
	assert (Refused ([&] { userDeniedSession.Login ("a", "x"); }));
	Script passDenied { { "+OK", "+OK", ".", "+OK", "-ERR no" } };
	Pop3Session passDeniedSession (passDenied);
	assert (Refused ([&] { passDeniedSession.Login ("a", "x"); }));

	// STAT bounds and malformed replies.
	Script stat = LoggedIn ();
	stat.replies.push_back ("+OK 2 300");
	Pop3Session statSession (stat);
	statSession.Login ("a", "x");
	auto status = statSession.Stat ();
	assert (status.count == 2 && status.size == 300 && stat.stat && !stat.dele && stat.replies.empty ());
	Script maxStat = LoggedIn ();
	maxStat.replies.push_back ("+OK 1024 0");
	Pop3Session maxStatSession (maxStat);
	maxStatSession.Login ("a", "x");
	assert (maxStatSession.Stat ().count == MaxMessages);
	auto BadStat = [&] (const std::string & reply)
	{
		Script script = LoggedIn ();
		script.replies.push_back (reply);
		Pop3Session session (script);
		session.Login ("a", "x");
		return Refused ([&] { (void)session.Stat (); });
	};
	assert (BadStat ("-ERR no"));
	assert (BadStat ("+OK"));
	assert (BadStat ("+OK 2"));
	assert (BadStat ("+OK 2  300"));
	assert (BadStat ("+OK 2 300 extra"));
	assert (BadStat ("+OK 0 1"));
	assert (BadStat ("+OK x 300"));
	assert (BadStat ("+OK 2 x"));
	assert (BadStat ("+OK -1 300"));
	assert (BadStat ("+OK 1025 300"));
	assert (BadStat ("+OK 2 184467440737095516160"));

	// LIST scan numbering, size cap, truncation and dot unstuffing.
	Script list = LoggedIn ();
	list.replies.push_back ("+OK scan listing follows");
	list.replies.push_back ("1 10");
	list.replies.push_back ("2 262144");
	list.replies.push_back (".");
	Pop3Session listSession (list);
	listSession.Login ("a", "x");
	auto listings = listSession.List ();
	assert (listings.size () == 2 && listings[0].number == 1 && listings[0].size == 10);
	assert (listings[1].number == 2 && listings[1].size == MaxMessage);
	assert (list.list && !list.dele && list.replies.empty ());
	Script emptyList = LoggedIn ();
	emptyList.replies.push_back ("+OK");
	emptyList.replies.push_back (".");
	Pop3Session emptyListSession (emptyList);
	emptyListSession.Login ("a", "x");
	assert (emptyListSession.List ().empty ());
	auto BadList = [&] (const std::vector<std::string> & lines)
	{
		Script script = LoggedIn ();
		for (const auto & line : lines) script.replies.push_back (line);
		Pop3Session session (script);
		session.Login ("a", "x");
		return Refused ([&] { (void)session.List (); });
	};
	assert (BadList ({ "-ERR no" }));
	assert (BadList ({ "+OK", "1" }));
	assert (BadList ({ "+OK", "1 10 20" }));
	assert (BadList ({ "+OK", "0 10" }));
	assert (BadList ({ "+OK", "2 10" }));
	assert (BadList ({ "+OK", "1 10", "1 20" }));
	assert (BadList ({ "+OK", "1 " + std::to_string (MaxMessage + 1) }));
	assert (BadList ({ "+OK", "1 -1" }));
	assert (BadList ({ "+OK", "1 10" }));
	assert (BadList ({ "+OK", "..1 10", "." }));
	std::vector<std::string> tooManyList { "+OK" };
	for (unsigned i = 1; i <= MaxMessages + 1; ++i) tooManyList.push_back (std::to_string (i) + " 1");
	assert (BadList (tooManyList));

	// UIDL capability gating, canonical ids and malformed replies.
	Script noUidl = LoggedIn ();
	Pop3Session noUidlSession (noUidl);
	noUidlSession.Login ("a", "x");
	assert (!noUidlSession.Uidl () && !noUidl.uidl && noUidl.replies.empty ());
	Script uidls = LoggedIn ({ "UIDL" });
	uidls.replies.push_back ("+OK");
	uidls.replies.push_back ("1 abc.def");
	uidls.replies.push_back ("2 " + std::string (MaxUidlLength, 'z'));
	uidls.replies.push_back (".");
	Pop3Session uidlSession (uidls);
	uidlSession.Login ("a", "x");
	auto entries = uidlSession.Uidl ();
	assert (entries && entries->size () == 2 && (*entries)[0].number == 1);
	assert ((*entries)[0].id == "abc.def" && (*entries)[1].number == 2);
	assert ((*entries)[1].id == std::string (MaxUidlLength, 'z'));
	assert (uidls.uidl && !uidls.dele && uidls.replies.empty ());
	Script emptyUidl = LoggedIn ({ "UIDL" });
	emptyUidl.replies.push_back ("+OK");
	emptyUidl.replies.push_back (".");
	Pop3Session emptyUidlSession (emptyUidl);
	emptyUidlSession.Login ("a", "x");
	auto noEntries = emptyUidlSession.Uidl ();
	assert (noEntries && noEntries->empty ());
	auto BadUidl = [&] (const std::vector<std::string> & lines)
	{
		Script script = LoggedIn ({ "UIDL" });
		for (const auto & line : lines) script.replies.push_back (line);
		Pop3Session session (script);
		session.Login ("a", "x");
		return Refused ([&] { (void)session.Uidl (); });
	};
	assert (BadUidl ({ "-ERR no" }));
	assert (BadUidl ({ "+OK", "1" }));
	assert (BadUidl ({ "+OK", "1 " }));
	assert (BadUidl ({ "+OK", "1 bad\x1b" }));
	assert (BadUidl ({ "+OK", "1 has space" }));
	assert (BadUidl ({ "+OK", "1 " + std::string (MaxUidlLength + 1, 'a') }));
	assert (BadUidl ({ "+OK", "2 id" }));
	assert (BadUidl ({ "+OK", "1 same", "2 same" }));
	assert (BadUidl ({ "+OK", "1 id" }));

	// TOP headers and bounded RETR fallback when TOP is unsupported.
	Script topScript = LoggedIn ({ "TOP" });
	topScript.replies.push_back ("+OK headers follow");
	topScript.replies.push_back ("From: alice");
	topScript.replies.push_back ("Subject: hello");
	topScript.replies.push_back ("");
	topScript.replies.push_back (".");
	Pop3Session topSession (topScript);
	topSession.Login ("a", "x");
	auto topHeaders = topSession.FetchHeaders (1);
	assert (topHeaders.from == "alice" && topHeaders.subject == "hello");
	assert (topScript.top && !topScript.retr && !topScript.listOne && topScript.replies.empty ());
	Script fallback = LoggedIn ({ "TOP" });
	fallback.replies.push_back ("-ERR not supported");
	fallback.replies.push_back ("+OK 2 32");
	fallback.replies.push_back ("+OK");
	fallback.replies.push_back ("From: bob");
	fallback.replies.push_back ("Subject: fallback");
	fallback.replies.push_back ("");
	fallback.replies.push_back (".");
	Pop3Session fallbackSession (fallback);
	fallbackSession.Login ("a", "x");
	auto fallbackHeaders = fallbackSession.FetchHeaders (2);
	assert (fallbackHeaders.from == "bob" && fallbackHeaders.subject == "fallback");
	assert (fallback.top && fallback.listOne && fallback.retr && fallback.replies.empty ());
	Script noTop = LoggedIn ();
	noTop.replies.push_back ("+OK 1 15");
	noTop.replies.push_back ("+OK");
	noTop.replies.push_back ("From: carol");
	noTop.replies.push_back ("");
	noTop.replies.push_back (".");
	Pop3Session noTopSession (noTop);
	noTopSession.Login ("a", "x");
	assert (noTopSession.FetchHeaders (1).from == "carol");
	assert (!noTop.top && noTop.listOne && noTop.retr);
	Script badTop = LoggedIn ({ "TOP" });
	badTop.replies.push_back ("+BAD");
	Pop3Session badTopSession (badTop);
	badTopSession.Login ("a", "x");
	assert (Refused ([&] { (void)badTopSession.FetchHeaders (1); }));
	assert (!badTop.retr);
	Script badTopHeaders = LoggedIn ({ "TOP" });
	badTopHeaders.replies.push_back ("+OK");
	badTopHeaders.replies.push_back ("NoColon");
	badTopHeaders.replies.push_back (".");
	Pop3Session badTopHeadersSession (badTopHeaders);
	badTopHeadersSession.Login ("a", "x");
	assert (Refused ([&] { (void)badTopHeadersSession.FetchHeaders (1); }));
	Script truncatedTop = LoggedIn ({ "TOP" });
	truncatedTop.replies.push_back ("+OK");
	truncatedTop.replies.push_back ("From: x");
	Pop3Session truncatedTopSession (truncatedTop);
	truncatedTopSession.Login ("a", "x");
	assert (Refused ([&] { (void)truncatedTopSession.FetchHeaders (1); }));
	Script oversizeHeaders = LoggedIn ({ "TOP" });
	oversizeHeaders.replies.push_back ("-ERR unsupported");
	oversizeHeaders.replies.push_back ("+OK 1 " + std::to_string (MaxMessage + 1));
	Pop3Session oversizeHeadersSession (oversizeHeaders);
	oversizeHeadersSession.Login ("a", "x");
	assert (Refused ([&] { (void)oversizeHeadersSession.FetchHeaders (1); }));
	assert (!oversizeHeaders.retr);
	Script zeroHeaders = LoggedIn ({ "TOP" });
	Pop3Session zeroHeadersSession (zeroHeaders);
	zeroHeadersSession.Login ("a", "x");
	assert (Refused ([&] { (void)zeroHeadersSession.FetchHeaders (0); }));
	assert (!zeroHeaders.top);

	// RETR advertised/actual caps, dot-only body, EOF and line bounds.
	Script retrieveScript = LoggedIn ();
	retrieveScript.replies.push_back ("+OK 1 26");
	retrieveScript.replies.push_back ("+OK");
	retrieveScript.replies.push_back ("Subject: test");
	retrieveScript.replies.push_back ("");
	retrieveScript.replies.push_back ("..dot");
	retrieveScript.replies.push_back ("..");
	retrieveScript.replies.push_back (".");
	Pop3Session retrieveSession (retrieveScript);
	retrieveSession.Login ("a", "x");
	auto retrieved = retrieveSession.Retrieve (1);
	assert (retrieved.subject == "test" && retrieved.body == ".dot\n.\n");
	assert (retrieveScript.listOne && retrieveScript.retr && !retrieveScript.dele);
	assert (retrieveScript.replies.empty ());
	auto RetrieveLines = [&] (const std::vector<std::string> & lines, const std::string & listReply)
	{
		Script script = LoggedIn ();
		script.replies.push_back (listReply);
		script.replies.push_back ("+OK");
		for (const auto & line : lines) script.replies.push_back (line);
		Pop3Session session (script);
		session.Login ("a", "x");
		return session.Retrieve (1);
	};
	const std::string normalList = "+OK 1 20";
	auto dotOnly = RetrieveLines ({ "Subject: dot", "", "..", "." }, "+OK 1 19");
	assert (dotOnly.body == ".\n");
	Script bigAdvert = LoggedIn ();
	bigAdvert.replies.push_back ("+OK 1 " + std::to_string (MaxMessage + 1));
	Pop3Session bigAdvertSession (bigAdvert);
	bigAdvertSession.Login ("a", "x");
	assert (Refused ([&] { (void)bigAdvertSession.Retrieve (1); }));
	assert (!bigAdvert.retr);
	assert (Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", "body" }, normalList); }));
	assert (Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", ".bad", "." }, normalList); }));
	assert (
		Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", std::string (MaxLine + 1, 'a'), "." }, normalList); }));
	auto maxLine = RetrieveLines (
		{ "Subject: x", "", std::string (MaxLine, 'a'), "." }, "+OK 1 " + std::to_string (MaxLine + 16));
	assert (maxLine.body == std::string (MaxLine, 'a') + "\n");
	assert (Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", "bad\nline", "." }, normalList); }));
	assert (
		Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", std::string ("bad\0line", 8), "." }, normalList); }));
	std::vector<std::string> hugeMessage { "Subject: huge", "" };
	for (unsigned i = 0; i < 131; ++i) hugeMessage.push_back (std::string (2000, 'a'));
	hugeMessage.push_back (".");
	const std::string maxList = "+OK 1 " + std::to_string (MaxMessage);
	assert (Refused ([&] { (void)RetrieveLines (hugeMessage, maxList); }));
	std::vector<std::string> capLines { "Subject: cap", "" };
	for (unsigned i = 0; i < 130; ++i) capLines.push_back (std::string (2000, 'a'));
	capLines.push_back (std::string (1866, 'a'));
	capLines.push_back (".");
	auto capped = RetrieveLines (capLines, maxList);
	assert (capped.body.size () == 261997);
	capLines[capLines.size () - 2] += 'a';
	assert (Refused ([&] { (void)RetrieveLines (capLines, maxList); }));

	// RSET and QUIT require acknowledgments. Never issue DELE.
	Script control = LoggedIn ();
	control.replies.push_back ("+OK reset");
	control.replies.push_back ("+OK bye");
	Pop3Session controlSession (control);
	controlSession.Login ("a", "x");
	controlSession.Reset ();
	controlSession.Quit ();
	assert (control.rset && control.quit && !control.dele && control.replies.empty ());
	Script badReset = LoggedIn ();
	badReset.replies.push_back ("-ERR");
	Pop3Session badResetSession (badReset);
	badResetSession.Login ("a", "x");
	assert (Refused ([&] { badResetSession.Reset (); }));
	Script badQuit = LoggedIn ();
	badQuit.replies.push_back ("-ERR");
	Pop3Session badQuitSession (badQuit);
	badQuitSession.Login ("a", "x");
	assert (Refused ([&] { badQuitSession.Quit (); }));

	// Bounded summaries combine STAT, LIST, optional UIDL and TOP.
	Script mailbox = LoggedIn ({ "UIDL", "TOP" });
	mailbox.replies.push_back ("+OK 2 60");
	mailbox.replies.push_back ("+OK scan");
	mailbox.replies.push_back ("1 30");
	mailbox.replies.push_back ("2 30");
	mailbox.replies.push_back (".");
	mailbox.replies.push_back ("+OK uid");
	mailbox.replies.push_back ("1 one");
	mailbox.replies.push_back ("2 two");
	mailbox.replies.push_back (".");
	mailbox.replies.push_back ("+OK top one");
	mailbox.replies.push_back ("From: a");
	mailbox.replies.push_back ("Subject: first");
	mailbox.replies.push_back ("");
	mailbox.replies.push_back (".");
	mailbox.replies.push_back ("+OK top two");
	mailbox.replies.push_back ("From: b");
	mailbox.replies.push_back ("Subject: second");
	mailbox.replies.push_back ("");
	mailbox.replies.push_back (".");
	mailbox.replies.push_back ("+OK bye");
	auto listed = ListMailbox (mailbox, "a", "x");
	assert (listed.capabilities.uidl && listed.capabilities.top);
	assert (listed.messages.size () == 2);
	assert (listed.messages[0].number == 1 && listed.messages[0].size == 30 && listed.messages[0].uid == "one");
	assert (listed.messages[0].headers.from == "a" && listed.messages[0].headers.subject == "first");
	assert (listed.messages[1].number == 2 && listed.messages[1].size == 30 && listed.messages[1].uid == "two");
	assert (listed.messages[1].headers.from == "b" && listed.messages[1].headers.subject == "second");
	assert (mailbox.stat && mailbox.list && mailbox.uidl && mailbox.quit && !mailbox.dele);
	assert (mailbox.replies.empty ());
	Script bare = LoggedIn ();
	bare.replies.push_back ("+OK 1 10");
	bare.replies.push_back ("+OK");
	bare.replies.push_back ("1 10");
	bare.replies.push_back (".");
	bare.replies.push_back ("+OK bye");
	auto bareList = ListMailbox (bare, "a", "x", false);
	assert (bareList.messages.size () == 1 && bareList.messages[0].number == 1);
	assert (bareList.messages[0].size == 10 && bareList.messages[0].uid.empty ());
	assert (bareList.messages[0].headers.from.empty () && bareList.messages[0].headers.subject.empty ());
	assert (!bare.uidl && !bare.top && !bare.retr && bare.stat && bare.list && bare.quit && !bare.dele);
	Script countMismatch = LoggedIn ();
	countMismatch.replies.push_back ("+OK 2 40");
	countMismatch.replies.push_back ("+OK");
	countMismatch.replies.push_back ("1 10");
	countMismatch.replies.push_back (".");
	Pop3Session countMismatchSession (countMismatch);
	countMismatchSession.Login ("a", "x");
	assert (Refused ([&] { (void)countMismatchSession.Summaries (false); }));
	Script uidMismatch = LoggedIn ({ "UIDL" });
	uidMismatch.replies.push_back ("+OK 2 40");
	uidMismatch.replies.push_back ("+OK");
	uidMismatch.replies.push_back ("1 10");
	uidMismatch.replies.push_back ("2 30");
	uidMismatch.replies.push_back (".");
	uidMismatch.replies.push_back ("+OK");
	uidMismatch.replies.push_back ("1 only");
	uidMismatch.replies.push_back (".");
	Pop3Session uidMismatchSession (uidMismatch);
	uidMismatchSession.Login ("a", "x");
	assert (Refused ([&] { (void)uidMismatchSession.Summaries (false); }));
	Script noLogin { };
	assert (Refused ([&] { (void)ListMailbox (noLogin, "a", ""); }));
	assert (noLogin.sends == 0);
	return 0;
}
