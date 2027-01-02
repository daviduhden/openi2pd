/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: scripted read-only IMAP transactions and framing.
 */

#include "mail/ChannelInput.h"
#include "mail/ImapWorkspace.h"
#include "mail/UiInput.h"
#include <algorithm>
#include <cassert>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/evp.h>

namespace
{
using namespace i2p::mail;
using namespace i2p::mail::workspace;

template <class Operation> bool Refused (Operation operation, std::optional<Reason> expected = std::nullopt)
{
	try { operation (); }
	catch (const Failure & failure) { return !expected || failure.reason == *expected; }
	return false;
}

void Routes ()
{
	const auto parse = [] (std::initializer_list<std::string_view> args)
	{ return Options::Parse ({ args.begin (), args.size () }); };
	const auto defaults = parse ({ });
	assert (defaults && defaults->Incoming () == Service::POP3);
	assert (defaults->Route (Service::POP3).Encode () == "mail 7660 110 pop.postman.i2p");
	assert (Refused ([&] { (void)defaults->Route (Service::IMAP); }, Reason::InvalidInput));
#ifdef _WIN32
	const auto socketPath = "C:\\private\\socket";
	const auto filesPath = "C:\\private\\files";
#else
	const auto socketPath = "/private/socket";
	const auto filesPath = "/private/files";
#endif
	const auto options = parse ({ "--imap", "inbox.i2p", "--socket", socketPath,
		"--keymap", "vi", "--attachments", filesPath, "--lang", "es" });
	assert (options && !options->external && options->Incoming () == Service::IMAP);
	assert (options->Route (Service::IMAP).Encode () == "mail 7661 143 inbox.i2p");
	assert (options->Route (Service::SMTP).Encode () == "mail 7659 25 smtp.postman.i2p");
	const auto base32 = std::string (52, 'a') + ".b32.i2p";
	assert (parse ({ "--imap", base32 }));
	assert (Refused ([&] { (void)options->Route (Service::POP3); }, Reason::InvalidInput));
	assert (!parse ({ "--imap" }));
	assert (!parse ({ "--imap", "a.i2p", "--imap", "b.i2p" }));
	assert (!parse ({ "--imap", "a.i2p", "--trust-external-tunnel" }));
	assert (!parse ({ "--trust-external-tunnel", "--imap", "a.i2p" }));
	for (const auto * bad : { "", "127.0.0.1", "localhost", "mail.invalid", "a.i2p:143",
			"imap://a.i2p", "user@a.i2p", "a.i2p\n", "a.b32.i2p", "router.i2p", "a..i2p" })
		assert (!parse ({ "--imap", bad }));

	const auto withFolder = parse ({ "--imap", "inbox.i2p", "--imap-folder", "Archive/2026" });
	assert (withFolder && withFolder->imapFolder == "Archive/2026"
		&& withFolder->Route (Service::IMAP).Encode () == "mail 7661 143 inbox.i2p");
	const auto reordered = parse ({ "--imap-folder", "My Folder", "--imap", "inbox.i2p" });
	assert (reordered && reordered->imapFolder == "My Folder");
	for (const auto * good : { "My Folder", "Sent & Drafts", "Quote\"Back\\Slash", "Archivo ñandú",
			"日本語", "INBOX", "inbox", "Archive/2026" })
	{
		const auto folder = parse ({ "--imap", "inbox.i2p", "--imap-folder", good });
		assert (folder && folder->imapFolder == good);
	}
	const std::string maximumFolder (256, 'a');
	assert (parse ({ "--imap", "inbox.i2p", "--imap-folder", std::string_view (maximumFolder) }));
	for (const auto * bad : { "", " ", " Sent", "Sent ", "A*B", "A%B", "A\nB", "A\rB",
			"A\tB", "A\x7f" "B", "A\xe2\x81\xa5", "\xcc\x81" "Archive", "--lang" })
		assert (!parse ({ "--imap", "inbox.i2p", "--imap-folder", bad }));
	const std::string nulFolder ("A\0B", 3);
	const std::string invalidUtf8 ("\xC0\xAF", 2);
	const std::string longFolder (257, 'a');
	assert (!parse ({ "--imap", "inbox.i2p", "--imap-folder", std::string_view (nulFolder) }));
	assert (!parse ({ "--imap", "inbox.i2p", "--imap-folder", std::string_view (invalidUtf8) }));
	assert (!parse ({ "--imap", "inbox.i2p", "--imap-folder", std::string_view (longFolder) }));
	assert (!parse ({ "--imap-folder", "Archive" }));
	assert (!parse ({ "--imap", "inbox.i2p", "--imap-folder" }));
	assert (!parse ({ "--imap", "inbox.i2p", "--imap-folder", "A", "--imap-folder", "B" }));
	assert (!parse ({ "--trust-external-tunnel", "--imap-folder", "Archive" }));
	assert (!parse ({ "--imap-folder", "Archive", "--trust-external-tunnel" }));
}

// Use the production reader with arbitrary packet boundaries.
// Check the allowed commands as they arrive. No credential operand
// or transcript is copied into test reports or retained for review.
struct Wire
{
	explicit Wire (std::string replies, size_t chunk = 4096) : data (std::move (replies)), fragment (chunk) { }
	std::string data;
	size_t fragment;
	std::string generation = "listener";
	std::string uids = "9";
	std::string examine = "3 EXAMINE INBOX\r\n";
	size_t next = 0, writes = 0, auth = 0, examines = 0, inventories = 0, headers = 0, reads = 0, logouts = 0, literals = 0;
	bool challenge = false, terminator = false;
	ChannelInput input;

	const auto & Generation () const { return generation; }

	void Send (std::string_view command)
	{
		++writes;
		if (std::exchange (challenge, false))
		{
			++auth;
			assert (command.size () == 8 || command.size () == 260);
			assert (command.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/=")
				== command.npos);
			Secret decoded;
			const int length = EVP_DecodeBlock (reinterpret_cast<unsigned char *> (decoded.bytes.data ()),
				reinterpret_cast<const unsigned char *> (command.data ()), static_cast<int> (command.size ()));
			assert (command.size () == 8 ? length == 6 && command.ends_with ("==")
				: length == 195 && command.ends_with ('=') && !command.ends_with ("=="));
			const size_t userLength = command.size () == 8 ? 1 : 64;
			assert (!decoded.bytes.front () && !decoded.bytes[userLength + 1]);
			assert (decoded.bytes[1] == 'u' || decoded.bytes[1] == 'v');
			assert (decoded.bytes[userLength + 2] == 'x');
			terminator = true;
		}
		else if (std::exchange (terminator, false)) assert (command == "\r\n");
		else if (command == "1 CAPABILITY\r\n") assert (writes == 1);
		else if (command == "2 AUTHENTICATE PLAIN\r\n") challenge = true;
		else if (command == examine)
		{
			++examines;
			assert (auth == 1);
		}
		else if (command == "4 UID FETCH 1:* (UID RFC822.SIZE)\r\n") ++inventories;
		else if (command == "5 UID FETCH " + uids + " (UID BODY.PEEK[HEADER])\r\n") ++headers;
		else if (command == "5 UID FETCH " + uids + " (UID BODY.PEEK[])\r\n") ++reads;
		else
		{
			assert (command == std::to_string (4 + inventories + headers + reads) + " LOGOUT\r\n");
			++logouts;
		}
	}

	size_t Fill (std::span<char> buffer)
	{
		const auto size = std::min ({ buffer.size (), fragment, data.size () - next });
		std::copy_n (data.data () + next, size, buffer.data ());
		next += size;
		return size;
	}

	std::string Line () { return input.Line ([this] (auto buffer) { return Fill (buffer); }); }
	std::string Literal (size_t size)
	{
		++literals;
		return input.Literal (size, [this] (auto buffer) { return Fill (buffer); });
	}
};

const std::string greeting = "* OK [CAPABILITY IMAP4rev1 AUTH=PLAIN] ready\r\n";
const std::string caps = "* CAPABILITY IMAP4rev1 IMAP4rev2 auth=PLAIN SASL-IR\r\n1 OK done\r\n";
const std::string login = greeting + caps + "+ \r\n2 OK [CAPABILITY IMAP4rev1] done\r\n";
const std::string firstHeader = "Subject: One\r\n\r\n";
const std::string lastHeader = "Subject: Two\r\n\r\n";
const std::string message = lastHeader + "Line\r\n.\r\n5 OK still inside the literal\r\nend";

std::string ExamineNamed (size_t count, const std::string & mailbox, unsigned validity = 17)
{
	return login + "* FLAGS (\\Seen \\Deleted)\r\n* LIST () \"/\" " + mailbox + "\r\n"
		"* OK [PERMANENTFLAGS ()] read only\r\n* " + std::to_string (count) + " EXISTS\r\n* 0 RECENT\r\n"
		"* OK [UIDNEXT 5000] next\r\n* OK [UIDVALIDITY " + std::to_string (validity)
		+ "] mailbox\r\n3 OK [READ-ONLY] ready\r\n";
}

std::string Examine (size_t count, unsigned validity = 17)
{
	return ExamineNamed (count, "INBOX", validity);
}

std::string Row (size_t ordinal, unsigned uid, size_t size)
{
	return "* " + std::to_string (ordinal) + " FETCH (UID " + std::to_string (uid)
		+ " RFC822.SIZE " + std::to_string (size) + ")\r\n";
}

std::string Single (size_t size = message.size (), unsigned validity = 17, unsigned uid = 9)
{
	return Examine (1, validity) + Row (1, uid, size) + "4 OK done\r\n";
}

std::string Two ()
{
	return Examine (2) + "* 2 FETCH (RFC822.SIZE " + std::to_string (message.size ())
		+ " UID 9)\r\n" + Row (1, 3, 32) + "4 OK inventory\r\n";
}

std::string Data (size_t ordinal, unsigned uid, const std::string & data, bool header, bool leading)
{
	const auto id = "UID " + std::to_string (uid);
	return "* " + std::to_string (ordinal) + " FETCH (" + (leading ? id + " " : "")
		+ (header ? "BODY[HEADER] " : "BODY[] ") + "{" + std::to_string (data.size ()) + "}\r\n"
		+ data + (leading ? "" : " " + id) + ")\r\n";
}

std::string Logout (unsigned tag)
{
	return "* BYE done\r\n" + std::to_string (tag) + " OK done\r\n";
}

void Authentication ()
{
	for (const auto * bad : { "* PREAUTH ready\r\n", "* BYE closed\r\n", "* OK [CAPABILITY IMAP4rev1 "
			"AUTH=PLAIN STARTTLS] ready\r\n", "* OK [CAPABILITY IMAP4rev2 AUTH=PLAIN LOGINDISABLED] ready\r\n",
			"* OK bad\n", "* OK bad\rname\r\n" })
	{
		Wire wire (bad);
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (!wire.writes);
	}
	for (const auto * bad : { "IMAP4rev1", "AUTH=PLAIN", "IMAP4rev1 AUTH=LOGIN", "IMAP4rev1 AUTH=PLAINX",
			"IMAP4rev1 AUTH=PLAIN LOGINDISABLED", "IMAP4rev2 auth=plain starttls",
			"IMAP4rev2  AUTH=PLAIN", "IMAP4rev2 AUTH=PLAIN AUTH=plain" })
	{
		Wire wire (greeting + "* CAPABILITY " + bad + "\r\n1 OK done\r\n");
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (wire.writes == 1 && !wire.auth);
	}
	for (const auto & bad : { std::string ("1 OK missing\r\n"), std::string ("1 NO denied\r\n"),
			std::string ("* CAPABILITY IMAP4rev2 AUTH=PLAIN\r\n2 OK wrong tag\r\n"),
			caps + "+ unexpected\r\n", caps + "2 OK unsolicited\r\n", caps + "2 BAD denied\r\n" })
	{
		Wire wire (greeting + bad);
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (!wire.auth && !wire.reads);
	}
	Wire repeated (greeting + caps + "+ \r\n+ \r\n");
	assert (Refused ([&] { (void)ScanImap (repeated, "u", "x", false, nullptr); }));
	assert (repeated.auth == 1);
	Wire rejected (greeting + caps + "+ \r\n2 NO refused\r\n");
	assert (Refused ([&] { (void)ScanImap (rejected, "u", "x", false, nullptr); }, Reason::Authentication));
	assert (rejected.auth == 1 && rejected.writes == 4);
	Wire invalid ("");
	assert (Refused ([&] { (void)ScanImap (invalid, "u", "x\n", false, nullptr); }, Reason::InvalidInput));
	invalid.generation.clear ();
	assert (Refused ([&] { (void)ScanImap (invalid, "u", "x", false, nullptr); }, Reason::Stale));
	assert (!invalid.writes);
	Wire largest (Examine (0) + Logout (4), 1);
	const auto empty = ScanImap (largest, std::string (64, 'u'), std::string (128, 'x'), true, nullptr);
	assert (empty.list.messages.empty () && empty.uidValidity == 17);
	assert (largest.auth == 1 && largest.logouts == 1 && !largest.inventories && !largest.headers);
	const auto legacy = greeting + caps + "+ \r\n* CAPABILITY IMAP4rev1\r\n2 OK logged in\r\n";
	Wire separate (legacy + Examine (0).substr (login.size ()) + Logout (4));
	assert (ScanImap (separate, "u", "x", false, nullptr).list.messages.empty ());
	assert (separate.auth == 1 && separate.logouts == 1);
	Wire longCapability (greeting + "* CAPABILITY IMAP4rev1 AUTH=PLAIN "
		+ std::string (MaxCapabilityLine + 1, 'a') + "\r\n1 OK done\r\n");
	assert (Refused ([&] { (void)ScanImap (longCapability, "u", "x", false, nullptr); }));
	assert (!longCapability.auth);
	std::string many = greeting + "* CAPABILITY IMAP4rev2 AUTH=PLAIN";
	for (size_t i = 0; i < MaxCapabilities - 1; ++i) many += " X-" + std::to_string (i);
	Wire excessive (many + "\r\n1 OK done\r\n");
	assert (Refused ([&] { (void)ScanImap (excessive, "u", "x", false, nullptr); }));
	assert (!excessive.auth);
}

void ExamineResponses ()
{
	const std::string epoch = "* 0 EXISTS\r\n* OK [UIDVALIDITY 17] mailbox\r\n";
	const std::string done = "3 OK [READ-ONLY] ready\r\n" + Logout (4);
	const std::string flags = "* FLAGS (\\Seen $Junk)\r\n";
	const std::string recent = "* 0 RECENT\r\n";
	const std::string listed = "* LIST (\\HasNoChildren) \"/\" \"InBoX\"\r\n";
	const std::string permanent = "* OK [PERMANENTFLAGS (\\Seen \\*)] flags\r\n";
	const std::string next = "* OK [UIDNEXT 1] next\r\n";
	const std::string both = greeting + caps + "+ \r\n2 OK logged in\r\n";
	const std::string rev2 = "* OK ready\r\n* CAPABILITY IMAP4rev2 AUTH=PLAIN\r\n"
		"1 OK done\r\n+ \r\n2 OK logged in\r\n";
	// No ENABLE is sent. Dual-version servers retain rev1 semantics.
	Wire old (both + recent + epoch + flags + done);
	assert (ScanImap (old, "u", "x", false, nullptr).uidValidity == 17 && old.logouts == 1);
	Wire current (rev2 + listed + permanent + flags + next + epoch + done);
	assert (ScanImap (current, "u", "x", false, nullptr).uidValidity == 17 && current.logouts == 1);
	Wire compatible (rev2 + listed + permanent + flags + next + recent + epoch + done);
	assert (ScanImap (compatible, "u", "x", false, nullptr).uidValidity == 17 && compatible.logouts == 1);

	const auto reject = [&] (const std::string & prefix, const std::string & fields)
	{
		Wire wire (prefix + epoch + fields + done);
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (wire.auth == 1 && !wire.inventories && !wire.headers && !wire.reads && !wire.logouts);
	};
	reject (both, flags);
	reject (login, recent);
	reject (login, flags + recent + recent);
	reject (login, flags + "* 1 RECENT\r\n");
	reject (login, flags + recent + "* OK [UNSEEN 1] invalid\r\n");
	reject (login, flags + recent + flags);
	reject (login, flags + recent + permanent + permanent);
	for (const auto * bad : { "(\\*)", "(\\Seen \\seen)", "(\\Seen  keyword)", "(\\Seen) extra", "(", "())" })
		reject (login, recent + "* FLAGS " + bad + "\r\n");
	reject (rev2, permanent + flags + next);
	reject (rev2, listed + flags + next);
	reject (rev2, listed + permanent + flags);
	reject (rev2, listed + permanent + flags + next + recent + recent);
	reject (rev2, listed + permanent + flags + next + listed);
	reject (rev2, listed + flags + next + "* OK [PERMANENTFLAGS (\\Seen] invalid\r\n");
	for (const auto * bad : { "() NIL Drafts", "() NIL inbox extra", "() NIL {5}", "() INBOX",
			"() \"//\" INBOX", "() / INBOX", "(\\Noselect) NIL INBOX", "(\\NonExistent) NIL INBOX",
			"(\\Marked \\Unmarked) NIL INBOX", "(\\HasChildren \\HasNoChildren) NIL INBOX", "(invalid) NIL INBOX" })
		reject (rev2, permanent + flags + next + "* LIST " + bad + "\r\n");
}

void Inventory ()
{
	const auto legacy = login + "* FLAGS ()\r\n* 0 RECENT\r\n";
	for (const auto * bad : { "* 0 EXISTS\r\n", "* OK [UIDVALIDITY 17] missing count\r\n",
			"* 0 EXISTS\r\n* OK [UIDVALIDITY 0] zero\r\n",
			"* 0 EXISTS\r\n* OK [UIDVALIDITY 4294967296] overflow\r\n",
			"* 0 EXISTS\r\n* OK [UIDVALIDITY 01] leading zero\r\n",
			"* 0 EXISTS\r\n* OK [UIDVALIDITY 1] first\r\n* OK [UIDVALIDITY 2] changed\r\n",
			"* 0 EXISTS\r\n* OK [UIDVALIDITY 1] first\r\n* OK [UIDNOTSTICKY] unstable\r\n",
			"* 0 EXISTS\r\n* OK [UIDVALIDITY 1] first\r\n* 1 EXISTS\r\n",
			"* 1025 EXISTS\r\n* OK [UIDVALIDITY 1] excessive\r\n" })
	{
		Wire wire (legacy + bad + "3 OK [READ-ONLY] ready\r\n" + Logout (4));
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (!wire.inventories && !wire.reads && !wire.logouts);
	}
	for (const auto * bad : { "3 OK [READ-WRITE] ready", "3 OK ready", "3 NO refused", "4 OK [READ-ONLY] ready" })
	{
		Wire wire (legacy + "* 1 EXISTS\r\n* OK [UIDVALIDITY 1] first\r\n" + bad + "\r\n");
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (!wire.inventories);
	}
	for (const auto & bad : { Row (1, 3, 32), Row (1, 0, 32) + Row (2, 9, 20),
			Row (1, 3, 32) + Row (2, 3, 20), Row (1, 3, 32) + Row (1, 9, 20),
			Row (1, 3, 32) + Row (3, 9, 20), Row (1, 9, 32) + Row (2, 3, 20),
			Row (1, 3, 32) + Row (2, 5000, 20), Row (1, 3, 32) + "* 2 EXPUNGE\r\n",
			Row (1, 3, 32) + "* 2 FETCH (UID 9 RFC822.SIZE 9223372036854775808)\r\n",
			Row (1, 3, 32) + "* 2 FETCH (UID 4294967296 RFC822.SIZE 1)\r\n",
			Row (1, 3, 32) + "* 2 FETCH (UID 9 RFC822.SIZE 1 UID 9)\r\n" })
	{
		Wire wire (Examine (2) + bad + "4 OK inventory\r\n" + Logout (5));
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr); }));
		assert (wire.inventories == 1 && !wire.headers && !wire.reads);
	}
	Wire oversized (Single (MaxMessage + 1) + Logout (5));
	const auto large = ScanImap (oversized, "u", "x", true, nullptr);
	assert (!oversized.headers && !oversized.reads && large.list.messages.size () == 1);
	assert (Refused ([&] { (void)large.Select (0); }, Reason::TooLarge));
	Wire empty (Examine (0) + Logout (4));
	assert (!ReadImap (empty, "u", "x", 0).first && empty.logouts == 1);
	Wire rev2 ("* OK ready\r\n* CAPABILITY IMAP4rev2 AUTH=PLAIN\r\n1 OK done\r\n"
		"+ \r\n2 OK logged in\r\n* 1 EXISTS\r\n* FLAGS (\\Seen)\r\n* LIST () NIL INBOX\r\n"
		"* OK [PERMANENTFLAGS ()] read only\r\n* OK [UIDNEXT 4294967295] next\r\n"
		"* OK [UIDVALIDITY 4294967295] mailbox\r\n3 OK [READ-ONLY] ready\r\n"
		"* 1 FETCH (UID 4294967294 RFC822.SIZE 7)\r\n4 OK inventory\r\n" + Logout (5));
	const auto high = ScanImap (rev2, "u", "x", false, nullptr);
	assert (high.uidValidity == 4294967295u && high.Select (0).row.uid == "4294967294");
	Wire full (Examine (MaxMessages));
	for (size_t i = 1; i <= MaxMessages; ++i)
		full.data += Row (i, static_cast<unsigned> (i), 32);
	full.data += "4 OK done\r\n" + Logout (5);
	const auto maximum = ScanImap (full, "u", "x", false, nullptr);
	assert (maximum.list.messages.size () == MaxMessages && !full.headers && !full.reads);
}

void Refresh ()
{
	const auto headers = Data (2, 9, lastHeader, true, false) + Data (1, 3, firstHeader, true, true);
	Wire initial (Two () + headers + "5 OK headers\r\n" + Logout (6), 1);
	initial.uids = "3,9";
	auto inbox = ScanImap (initial, "u", "x", true, nullptr);
	assert (initial.headers == 1 && initial.literals == 2 && !initial.reads && initial.logouts == 1);
	assert (inbox.Stable () && !inbox.list.capabilities.uidl && inbox.uidValidity == 17);
	assert (inbox.Filter ("two") == std::vector<size_t> { 1 });
	assert (inbox.Filter ("one") == std::vector<size_t> { 0 });
	Wire meta (Two () + Logout (5));
	const auto list = ScanImap (meta, "u", "x", false, &inbox);
	assert (!meta.headers && !meta.reads && !list.list.messages.back ().hasHeaders);
	Wire cache (Single () + Logout (5));
	const auto moved = ScanImap (cache, "u", "x", true, &inbox);
	assert (!cache.headers && moved.list.messages.front ().headers.subject == "Two");

	for (unsigned change = 0; change < 5; ++change)
	{
		const auto uid = change == 4 ? 10u : 9u;
		Wire changed (Single (message.size () + (change == 3), change == 2 ? 18 : 17, uid)
			+ Data (1, uid, firstHeader, true, false) + "5 OK done\r\n" + Logout (6));
		changed.uids = std::to_string (uid);
		if (!change) changed.generation = "different";
		const auto next = ScanImap (changed, change == 1 ? "v" : "u", "x", true, &inbox);
		assert (changed.headers == 1 && next.list.messages.front ().headers.subject == "One");
	}
	Maildrop box ("u");
	box.inbox = inbox;
	assert (!box.NumberedIndex (0, Service::IMAP) && box.NumberedIndex (2, Service::IMAP) == 1);
	assert (Refused ([&] { (void)box.NumberedIndex (1, Service::POP3); }, Reason::Stale));
	assert (Refused ([&] { (void)box.NumberedIndex (3, Service::IMAP); }, Reason::InvalidInput));
	const auto selected = inbox.Select (*box.NumberedIndex (2, Service::IMAP));
	const auto page = inbox.SelectHeaders (1);
	Wire untouched ("");
	assert (Refused ([&] { (void)Open (untouched, "u", "x", selected); }, Reason::Stale));
	assert (Refused ([&] { (void)LoadPage (untouched, "u", "x", page); }, Reason::Stale));
	assert (Refused ([&] { (void)OpenImap (untouched, "v", "x", selected); }, Reason::Stale));
	auto pop = selected;
	pop.uidValidity = 0;
	assert (Refused ([&] { (void)OpenImap (untouched, "u", "x", pop); }, Reason::Stale));
	untouched.generation = "other";
	assert (Refused ([&] { (void)OpenImap (untouched, "u", "x", selected); }, Reason::Stale));
	assert (Refused ([&] { (void)LoadImapPage (untouched, "u", "x", page); }, Reason::Stale));
	assert (!untouched.writes);
	Wire epoch (Examine (2, 18));
	assert (Refused ([&] { (void)OpenImap (epoch, "u", "x", selected); }, Reason::Stale));
	assert (!epoch.inventories && !epoch.reads);
	for (const auto & changed : { Single (message.size (), 17, 10), Single (message.size () + 1) })
	{
		Wire stale (changed);
		assert (Refused ([&] { (void)OpenImap (stale, "u", "x", selected); }, Reason::Stale));
		assert (!stale.reads);
	}
	Wire missing (Single ());
	assert (Refused ([&] { (void)LoadImapPage (missing, "u", "x", page); }, Reason::Stale));
	assert (!missing.headers);
	auto stale = page;
	++stale.rows.back ().size;
	Wire lastChanged (Two ());
	assert (Refused ([&] { (void)LoadImapPage (lastChanged, "u", "x", stale); }, Reason::Stale));
	assert (!lastChanged.headers);

	for (const auto & end : { std::string ("5 NO failed\r\n"), std::string ("5 OK done\r\n"),
			std::string ("5 OK done\r\n6 OK missing BYE\r\n"), std::string ("5 OK done\r\n* BYE gone\r\n"),
			std::string ("5 OK done\r\n* BYE [ALERT truncated\r\n6 OK done\r\n") })
	{
		Wire incomplete (Two () + Data (1, 3, lastHeader, true, true) + Data (2, 9, firstHeader, true, false) + end);
		incomplete.uids = "3,9";
		assert (Refused ([&] { inbox = LoadImapPage (incomplete, "u", "x", page); }));
		assert (incomplete.literals == 2 && inbox.list.messages[1].headers.subject == "Two");
	}
	Wire read (Single () + Data (1, 9, message, false, false) + "5 OK done\r\n" + Logout (6), 7);
	const auto result = OpenImap (read, "u", "x", selected);
	assert (read.reads == 1 && result.first == 2 && result.second.subject == "Two");
	assert (result.second.body == "Line\n.\n5 OK still inside the literal\nend");
}

void Pages ()
{
	const size_t count = HeaderWindow + 2;
	auto inventory = Examine (count);
	for (size_t i = 1; i <= count; ++i) inventory += Row (i, static_cast<unsigned> (i), 64);
	inventory += "4 OK done\r\n";
	Wire initial (inventory);
	initial.uids.clear ();
	for (size_t i = 3; i <= count; ++i)
	{
		if (!initial.uids.empty ()) initial.uids += ',';
		initial.uids += std::to_string (i);
		initial.data += Data (i, static_cast<unsigned> (i), firstHeader, true, true);
	}
	initial.data += "5 OK done\r\n" + Logout (6);
	auto inbox = ScanImap (initial, "u", "x", true, nullptr);
	assert (initial.headers == 1 && initial.literals == HeaderWindow);
	assert (!inbox.list.messages[1].hasHeaders && inbox.list.messages[2].hasHeaders);
	const auto selected = inbox.SelectHeaders (HeaderWindow);
	// UID 1 disappeared, shifting the whole selected page by one.
	Wire page (Examine (count - 1));
	page.uids.clear ();
	for (size_t i = 2; i <= count; ++i)
		page.data += Row (i - 1, static_cast<unsigned> (i), 64);
	page.data += "4 OK done\r\n";
	for (size_t i = 2; i < count; ++i)
	{
		if (!page.uids.empty ()) page.uids += ',';
		page.uids += std::to_string (i);
		page.data += Data (i - 1, static_cast<unsigned> (i), lastHeader, true, false);
	}
	page.data += "5 OK done\r\n" + Logout (6);
	inbox = LoadImapPage (page, "u", "x", selected);
	assert (page.literals == HeaderWindow && page.headers == 1 && !page.reads);
	assert (inbox.list.messages.front ().uid == "2" && !inbox.list.messages.back ().hasHeaders);
	assert (inbox.Filter ("two").size () == HeaderWindow);
}

void Mailboxes ()
{
	assert (!imap::EncodeMailbox (""));
	assert (imap::EncodeMailbox ("Archive/2026") && *imap::EncodeMailbox ("Archive/2026") == "Archive/2026");
	assert (imap::EncodeMailbox ("Sent & Drafts") && *imap::EncodeMailbox ("Sent & Drafts") == "Sent &- Drafts");
	assert (imap::EncodeMailbox ("Archivo ñandú")
		&& *imap::EncodeMailbox ("Archivo ñandú") == "Archivo &APE-and&APo-");
	assert (!imap::EncodeMailbox ("A*B"));
	assert (!imap::EncodeMailbox ("A\nB"));
	assert (imap::QuoteImapFolder ("A \"B\" \\ C") == "\"A \\\"B\\\" \\\\ C\"");
	assert (Refused ([&] { (void)imap::QuoteImapFolder ("A\xc2\x80" "B"); }, Reason::InvalidInput));
	assert (Refused ([&] { (void)imap::QuoteImapFolder ("A\xe2\x80\xae" "B"); }, Reason::InvalidInput));
	assert (!imap::SafeMailboxName ("Archive\xe2\x81\xa5"));
	assert (!imap::SafeMailboxName ("\xcc\x81" "Archive"));
	assert (Refused ([&] { (void)imap::QuoteImapFolder ("Archive\xe2\x81\xa5"); }, Reason::InvalidInput));
	assert (Refused ([&] { (void)imap::QuoteImapFolder ("\xcc\x81" "Archive"); }, Reason::InvalidInput));

	// A custom folder keeps read-only EXAMINE and the bounded inventory.
	{
		Wire wire (ExamineNamed (0, "\"Archive/2026\"") + Logout (4));
		wire.examine = "3 EXAMINE \"Archive/2026\"\r\n";
		const auto inbox = ScanImap (wire, "u", "x", false, nullptr, "Archive/2026");
		assert (inbox.list.messages.empty () && inbox.uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1 && wire.writes == 6);
		assert (!wire.inventories && !wire.headers && !wire.reads);
	}
	{
		Wire wire (ExamineNamed (0, "Archive") + Logout (4));
		wire.examine = "3 EXAMINE \"Archive\"\r\n";
		assert (ScanImap (wire, "u", "x", false, nullptr, "Archive").uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1);
	}
	// INBOX remains special and sends the unchanged bare command.
	{
		Wire wire (ExamineNamed (0, "\"InBoX\"") + Logout (4));
		assert (ScanImap (wire, "u", "x", false, nullptr, "inbox").uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1);
	}
	// Quoting, backslash escaping and modified UTF-7.
	{
		const std::string folder = "A \"quoted\" \\ folder";
		const std::string listed = "\"A \\\"quoted\\\" \\\\ folder\"";
		Wire wire (ExamineNamed (0, listed) + Logout (4));
		wire.examine = "3 EXAMINE " + listed + "\r\n";
		assert (ScanImap (wire, "u", "x", false, nullptr, folder).uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1);
	}
	{
		Wire wire (ExamineNamed (0, "\"Sent &- Drafts\"") + Logout (4));
		wire.examine = "3 EXAMINE \"Sent &- Drafts\"\r\n";
		assert (ScanImap (wire, "u", "x", false, nullptr, "Sent & Drafts").uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1);
	}
	{
		Wire wire (ExamineNamed (0, "\"Archivo &APE-and&APo-\"") + Logout (4));
		wire.examine = "3 EXAMINE \"Archivo &APE-and&APo-\"\r\n";
		assert (ScanImap (wire, "u", "x", false, nullptr, "Archivo ñandú").uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1);
	}
	// IMAP4rev2 alone uses UTF-8 mailbox names without modified UTF-7.
	{
		const std::string rev2Login = "* OK ready\r\n* CAPABILITY IMAP4rev2 AUTH=PLAIN\r\n"
			"1 OK done\r\n+ \r\n2 OK logged in\r\n";
		Wire wire (rev2Login + "* 0 EXISTS\r\n* FLAGS (\\Seen)\r\n"
			"* LIST () NIL \"Archivo ñandú\"\r\n"
			"* OK [PERMANENTFLAGS ()] read only\r\n* OK [UIDNEXT 1] next\r\n"
			"* OK [UIDVALIDITY 17] mailbox\r\n3 OK [READ-ONLY] ready\r\n" + Logout (4));
		wire.examine = "3 EXAMINE \"Archivo ñandú\"\r\n";
		assert (ScanImap (wire, "u", "x", false, nullptr, "Archivo ñandú").uidValidity == 17);
		assert (wire.examines == 1 && wire.logouts == 1);
		Wire missing (rev2Login + "* 0 EXISTS\r\n* FLAGS (\\Seen)\r\n"
			"* OK [PERMANENTFLAGS ()] read only\r\n* OK [UIDNEXT 1] next\r\n"
			"* OK [UIDVALIDITY 17] mailbox\r\n3 OK [READ-ONLY] ready\r\n" + Logout (4));
		missing.examine = "3 EXAMINE \"Archive\"\r\n";
		assert (Refused ([&] { (void)ScanImap (missing, "u", "x", false, nullptr, "Archive"); },
			Reason::Unsupported));
		assert (missing.examines == 1 && !missing.inventories && !missing.logouts);
	}
	// Selection identity and fresh sessions bind the selected folder.
	{
		Wire initial (ExamineNamed (1, "\"Archive/2026\"") + Row (1, 9, message.size ())
			+ "4 OK done\r\n" + Logout (5));
		initial.examine = "3 EXAMINE \"Archive/2026\"\r\n";
		const auto inbox = ScanImap (initial, "u", "x", false, nullptr, "Archive/2026");
		const auto selected = inbox.Select (0);
		Wire wrong ("");
		assert (Refused ([&] { (void)OpenImap (wrong, "u", "x", selected, "Other"); }, Reason::Stale));
		assert (!wrong.writes);
		Wire read (ExamineNamed (1, "\"Archive/2026\"") + Row (1, 9, message.size ())
			+ "4 OK done\r\n" + Data (1, 9, message, false, false) + "5 OK done\r\n" + Logout (6));
		read.examine = "3 EXAMINE \"Archive/2026\"\r\n";
		const auto result = OpenImap (read, "u", "x", selected, "Archive/2026");
		assert (result.first == 1 && result.second.subject == "Two");
		assert (read.examines == 1 && read.reads == 1 && read.logouts == 1);
	}
	{
		Wire untouched ("");
		assert (Refused ([&] { (void)ScanImap (untouched, "u", "x", false, nullptr, "A\nB"); },
			Reason::InvalidInput));
		assert (!untouched.writes);
	}
	// Malformed or mismatched LIST data and EXAMINE completions fail closed.
	const auto rejectList = [&] (const std::string & listed, std::optional<Reason> reason = std::nullopt)
	{
		Wire wire (login + "* FLAGS (\\Seen)\r\n* LIST " + listed + "\r\n"
			"* OK [PERMANENTFLAGS ()] read only\r\n* 0 EXISTS\r\n* 0 RECENT\r\n"
			"* OK [UIDNEXT 1] next\r\n* OK [UIDVALIDITY 17] mailbox\r\n"
			"3 OK [READ-ONLY] ready\r\n" + Logout (4));
		wire.examine = "3 EXAMINE \"Archive\"\r\n";
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr, "Archive"); }, reason));
		assert (wire.examines == 1 && !wire.inventories && !wire.headers && !wire.reads && !wire.logouts);
	};
	rejectList ("() \"/\" \"archive\"", Reason::Stale);
	rejectList ("() \"/\" \"Drafts\"", Reason::Stale);
	rejectList ("(\\Noselect) \"/\" \"Archive\"", Reason::Stale);
	rejectList ("(\\NonExistent) \"/\" \"Archive\"", Reason::Stale);
	rejectList ("(\\Marked \\Unmarked) \"/\" \"Archive\"", Reason::Stale);
	rejectList ("() \"/\" {7}");
	rejectList ("() \"/\" \"Archive\" extra");
	rejectList ("() \"/\" \"Archive\\q\"");
	rejectList ("() \"/\" \"Archive");
	rejectList ("() \"/\" \"\"");
	rejectList ("() \"//\" \"Archive\"");
	for (const auto * tail : { "3 OK [READ-WRITE] ready\r\n", "3 OK ready\r\n", "3 NO refused\r\n" })
	{
		Wire wire (login + "* FLAGS (\\Seen)\r\n* LIST () \"/\" \"Archive\"\r\n"
			"* OK [PERMANENTFLAGS ()] read only\r\n* 0 EXISTS\r\n* 0 RECENT\r\n"
			"* OK [UIDNEXT 1] next\r\n* OK [UIDVALIDITY 17] mailbox\r\n" + std::string (tail));
		wire.examine = "3 EXAMINE \"Archive\"\r\n";
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", false, nullptr, "Archive"); }));
		assert (wire.examines == 1 && !wire.inventories && !wire.logouts);
	}
}

void Framing ()
{
	for (const auto * bad : { "BODY[] {0}", "BODY[] {4+}", "BODY[] {99999999999999999999}",
			"BODY[] {262145}", "BODY[] {1}", "BODY[]<0> {5}", "BODY[TEXT] {5}", "BODY[] NIL",
			"BODY[] {5} extra", "BODY[] ~{5}", "BODY[] {-5}", "BODY[] {5" })
	{
		Wire wire (Single (5) + "* 1 FETCH (UID 9 " + bad + "\r\n");
		assert (Refused ([&] { (void)ReadImap (wire, "u", "x", 1); }));
		assert (wire.reads == 1 && !wire.literals);
	}
	for (const auto & bad : { Data (1, 8, message, false, false), Data (1, 8, message, false, true),
			Data (2, 9, message, false, false), Data (1, 9, message, true, false),
			Data (1, 9, std::string (message.size (), '\0'), false, false),
			Data (1, 9, message, false, true) + Data (1, 9, message, false, true),
			std::string ("* 1 EXPUNGE\r\n"), std::string ("* 2 EXISTS\r\n"), std::string () })
	{
		Wire wire (Single () + bad + "5 OK done\r\n" + Logout (6), 3);
		assert (Refused ([&] { (void)ReadImap (wire, "u", "x", 0); }));
		assert (!wire.logouts);
	}
	const auto response = Data (1, 9, message, false, true);
	for (size_t prefix = 0; prefix < response.size (); ++prefix)
	{
		Wire cut (Single () + response.substr (0, prefix), 3);
		assert (Refused ([&] { (void)ReadImap (cut, "u", "x", 0); }));
		assert (!cut.logouts);
	}
	for (const auto * bad : { "5 BAD refused\r\n", "4 OK previous\r\n", "* BYE done\r\n", "5 OKX invalid\r\n" })
	{
		Wire wire (Single () + response + bad);
		assert (Refused ([&] { (void)ReadImap (wire, "u", "x", 1); }));
		assert (wire.literals == 1 && !wire.logouts);
	}
	for (const auto & bad : { Data (1, 9, message, true, true), Data (1, 9, "Subject: no separator\r\n", true, false),
			std::string ("* 1 FETCH (UID 9 BODY[HEADER] {16389}\r\n") })
	{
		Wire wire (Single (MaxMessage) + bad + "5 OK done\r\n" + Logout (6));
		assert (Refused ([&] { (void)ScanImap (wire, "u", "x", true, nullptr); }));
		assert (wire.headers == 1 && !wire.reads);
	}
	Wire longLine (std::string (MaxLine, 'x') + "\r\n" + std::string (MaxLine + 1, 'x') + "\r\n", 1);
	assert (longLine.Line ().size () == MaxLine);
	assert (Refused ([&] { (void)longLine.Line (); }));
	Wire beforeAllocation ("");
	assert (Refused ([&] { (void)beforeAllocation.Literal (MaxMessage + 1); }, Reason::TooLarge));
}

void MessageExchange ()
{
	Outgoing draft;
	draft.to = "u";
	draft.bcc = "blind";
	draft.subject = "IMAP";
	draft.body = "Text";
	draft.attachments.push_back ({ "tiny.bin", std::string ("a\0b", 3) });
	const auto encoded = Draft ("sender", draft);
	assert (encoded.find ("Bcc:") == encoded.npos);
	Wire wire (Single (encoded.size ()) + Data (1, 9, encoded, false, true) + "5 OK done\r\n" + Logout (6), 1);
	const auto received = ReadImap (wire, "u", "x", 0);
	assert (received.first == 1 && received.second.subject == draft.subject && wire.logouts == 1);
	assert (received.second.attachments.size () == 1);
	assert (received.second.attachments.front ().data == draft.attachments.front ().data);
	const auto maximum = lastHeader + std::string (MaxMessage - lastHeader.size (), 'x');
	Wire large (Single (maximum.size ()) + Data (1, 9, maximum, false, false) + "5 OK done\r\n" + Logout (6));
	assert (ReadImap (large, "u", "x", 1).second.body.size () == maximum.size () - lastHeader.size ());
	Wire empty (Single (0) + Data (1, 9, "", false, true) + "5 OK done\r\n" + Logout (6));
	const auto blank = ReadImap (empty, "u", "x", 0);
	assert (blank.first == 1 && blank.second.body.empty ());
	assert (empty.reads == 1 && empty.logouts == 1);
	Wire zeroInventory (Single (0) + Logout (5));
	const auto zeroList = ScanImap (zeroInventory, "u", "x", false, nullptr);
	const auto zeroSelected = zeroList.Select (0);
	assert (zeroSelected.row.size == 0 && zeroSelected.row.uid == "9");
	Wire zeroOpen (Single (0) + Data (1, 9, "", false, true) + "5 OK done\r\n" + Logout (6));
	const auto zeroOpened = OpenImap (zeroOpen, "u", "x", zeroSelected);
	assert (zeroOpened.first == 1 && zeroOpened.second.body.empty ());
	assert (zeroOpen.reads == 1 && zeroOpen.logouts == 1);
}
}

int main ()
{
	Routes ();
	Authentication ();
	ExamineResponses ();
	Inventory ();
	Refresh ();
	Pages ();
	Mailboxes ();
	Framing ();
	MessageExchange ();
	return 0;
}
