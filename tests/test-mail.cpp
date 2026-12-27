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
	void Send (std::string_view input)
	{
		++sends;
		if (input == "CAPA\r\n") capa = true;
		if (input == "STAT\r\n") stat = true;
		if (input == "LIST\r\n") list = true;
		if (input.starts_with ("LIST ")) listOne = true;
		if (input == "UIDL\r\n") uidl = true;
		if (input.starts_with ("TOP ")) top = true;
		if (input == "RETR 2\r\n") retrieved = true;
		if (input.starts_with ("RETR ")) retr = true;
		if (input == "RSET\r\n") rset = true;
		if (input == "QUIT\r\n") quit = true;
		if (input.starts_with ("DELE")) dele = true;
		if (input == ".\r\n") submitted = true;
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
	assert (multipart->headers.from == "local" && multipart->headers.contentType == "multipart/mixed");
	assert (multipart->body.find ("img") == std::string::npos);
	assert (multipart->attachments.size () == 2);
	assert (multipart->attachments[0].contentType == "text/html");
	assert (multipart->attachments[1].contentType == "text/plain");
	assert (multipart->attachments[1].size == 6);
	assert (!Message::Parse (prefix + parts));
	assert (!Message::Parse ("Content-Type: text/html\r\n\r\nhidden"));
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
	auto injected = Headers::Parse ("Subject: hi\nBcc: evil\r\nFrom: a\r\n\r\n");
	assert (injected && injected->subject == "hi Bcc: evil" && injected->from == "a" && injected->cc.empty ());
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

	// Attachment descriptors are bounded metadata, never paths or data.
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
	assert (attached->attachments[0].size == 2);
	assert (attached->attachments[1].filename == "other.bin");
	assert (attached->attachments[1].contentType == "application/octet-stream");
	assert (attached->attachments[1].size == 2);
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
	Script inbox { { "+OK", "+OK", "+OK", "+OK 2 300", "+OK 2 70", "+OK", "Subject: hi", "", "..hello", "." } };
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
	assert (smtp.submitted && smtp.replies.empty ());
	assert (Refused ([&] { Send (lost, "a", "x", "b", "hello", "body"); }));
	assert (lost.submitted && lost.sends == smtp.sends);
	Script denied { { "220", "250", "334", "334", "535" } };
	assert (Refused ([&] { Send (denied, "a", "x", "b", "hello", "body"); }));
	assert (!denied.submitted);

	// POP3 session login, optional CAPA parsing and credential bounds.
	Script fullCaps = LoggedIn ({ "PIPELINING", "UIDL", "TOP", "IMPLEMENTATION demo", "SASL PLAIN" });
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
	fallback.replies.push_back ("+OK 2 20");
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
	noTop.replies.push_back ("+OK 1 12");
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
	retrieveScript.replies.push_back ("+OK 1 30");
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
	const std::string normalList = "+OK 1 10";
	auto dotOnly = RetrieveLines ({ "Subject: dot", "", "..", "." }, normalList);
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
	auto maxLine = RetrieveLines ({ "Subject: x", "", std::string (MaxLine, 'a'), "." }, normalList);
	assert (maxLine.body == std::string (MaxLine, 'a') + "\n");
	assert (Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", "bad\nline", "." }, normalList); }));
	assert (
		Refused ([&] { (void)RetrieveLines ({ "Subject: x", "", std::string ("bad\0line", 8), "." }, normalList); }));
	std::vector<std::string> hugeMessage { "Subject: huge", "" };
	for (unsigned i = 0; i < 131; ++i) hugeMessage.push_back (std::string (2000, 'a'));
	hugeMessage.push_back (".");
	assert (Refused ([&] { (void)RetrieveLines (hugeMessage, normalList); }));
	std::vector<std::string> capLines { "Subject: cap", "" };
	for (unsigned i = 0; i < 130; ++i) capLines.push_back (std::string (2000, 'a'));
	capLines.push_back (std::string (1866, 'a'));
	capLines.push_back (".");
	const std::string maxList = "+OK 1 " + std::to_string (MaxMessage);
	auto capped = RetrieveLines (capLines, maxList);
	assert (capped.body.size () == 261997);
	capLines[capLines.size () - 2] += 'a';
	assert (Refused ([&] { (void)RetrieveLines (capLines, maxList); }));

	// RSET/QUIT are bounded acknowledgements; DELE is never sent.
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
	mailbox.replies.push_back ("+OK 2 40");
	mailbox.replies.push_back ("+OK scan");
	mailbox.replies.push_back ("1 10");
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
	assert (listed.messages[0].number == 1 && listed.messages[0].size == 10 && listed.messages[0].uid == "one");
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
