/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: synthetic PGP/MIME framing and account bindings.
 */

#include "mail/PgpMime.h"
#include <cassert>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace i2p::mail;
using namespace i2p::mail::pgp;

const Binding Author { "Writer", std::string (40, 'A') };
const std::vector<Binding> Readers { { "To", std::string (64, 'B') }, { "Cc", std::string (40, 'C') },
	{ "Blind", std::string (40, 'D') } };
constexpr std::string_view SignatureBlock = "-----BEGIN PGP SIGNATURE-----\r\n\r\nQUJD\r\n=QUJD\r\n"
	"-----END PGP SIGNATURE-----\r\n";
constexpr std::string_view MessageBlock = "-----BEGIN PGP MESSAGE-----\r\n\r\nRA==\r\n-----END PGP MESSAGE-----\r\n";

// The armor bodies contain arbitrary bytes. This fixture checks
// the provider contract and exact inputs without cryptography.
struct Fake final : Provider
{
	unsigned signs = 0, encryptions = 0, checks = 0, decryptions = 0;
	bool refuse = false;
	std::string entity;
	Binding signer;
	std::vector<Binding> recipients;
	Detached detached { "-----BEGIN PGP SIGNATURE-----\nVersion: Synthetic\n\nQUJD\n=QUJD\n"
		"-----END PGP SIGNATURE-----\n", "pgp-sha256" };
	Signature signature { Author.fingerprint, "pgp-sha256", false };
	std::string ciphertext = "-----BEGIN PGP MESSAGE-----\n\nRA==\n-----END PGP MESSAGE-----";

	std::vector<Key> Keys (std::string_view) override { throw Failure { }; }
	Key Inspect (std::string_view) override { throw Failure { }; }
	void Import (std::string_view, std::string_view) override { throw Failure { }; }
	std::string Export (std::string_view) override { throw Failure { }; }

	Detached Sign (std::string_view content, const Binding & key) override
	{
		++signs;
		Require (!refuse, Reason::Protection);
		signer = key;
		entity = content;
		return detached;
	}

	std::string Encrypt (std::string_view content, std::span<const Binding> keys, const Binding * key) override
	{
		++encryptions;
		Require (!refuse, Reason::Protection);
		signer = key ? *key : Binding { };
		recipients.assign (keys.begin (), keys.end ());
		entity = content;
		return ciphertext;
	}

	Signature Verify (std::string_view content, std::string_view armor) override
	{
		++checks;
		// A provider failure must never masquerade as an SMTP reply.
		if (refuse) throw Failure { Reason::Rejected, 451 };
		Require (content == entity && armor == SignatureBlock, Reason::Protection);
		return signature;
	}

	Opened Decrypt (std::string_view armor) override
	{
		++decryptions;
		Require (!refuse && armor == MessageBlock, Reason::Protection);
		return { entity, signature };
	}
};

Outgoing Letter ()
{
	return { "To@MAIL.I2P", "Cc", "Blind", "Public", ".\nFrom here \nlast",
		{ { "file.bin", std::string ("a\0b", 3) } } };
}

bool Refused (auto operation, Reason expected = Reason::Protection)
{
	try { operation (); }
	catch (const Failure & failure) { return failure.reason == expected && !failure.smtpCode; }
	return false;
}

std::string Replace (std::string wire, std::string_view from, std::string_view to)
{
	const auto at = wire.find (from);
	assert (at != wire.npos);
	wire.replace (at, from.size (), to);
	return wire;
}

void MailboxBindings ()
{
	// GPGME supplies a lowercased address even for mixed-case UIDs.
	constexpr std::string_view address = "writer@mail.i2p";
	for (const auto * uid : { "Writer@mail.i2p", "<Writer@MAIL.I2P>", "A Name <Writer@mail.i2p>" })
	{
		assert (MatchesMailbox ("Writer", uid, address));
		assert (!MatchesMailbox ("writer", uid, address));
		assert (!MatchesMailbox ("Writer", uid, "other@mail.i2p"));
	}
	for (const auto * uid : { "Other <writer@mail.i2p>", "Writer <Other@mail.i2p>",
		"Other@mail.i2p <Writer@mail.i2p>", "Other (<Writer@mail.i2p>)",
		"Name <Writer@mail.i2p> <Other@mail.i2p>", "<Writer@mail.i2p> extra",
		"Name\r\n <Writer@mail.i2p>", "Name <Writer@mail.i2p", "Writer@mail.i2p.invalid" })
		assert (!MatchesMailbox ("Writer", uid, address));
	Key key { Author.fingerprint, true, true, false };
	assert (!key.Usable (true) && !key.Usable (false));
	key.trusted = true;
	assert (key.Usable (true) && key.Usable (false));
	for (const auto flag : { &Key::revoked, &Key::expired, &Key::disabled, &Key::invalid })
	{
		key.*flag = true;
		assert (!key.Usable (true) && !key.Usable (false));
		key.*flag = false;
	}
}

void PublicKeyFraming ()
{
	const std::string block = "-----BEGIN PGP PUBLIC KEY BLOCK-----\nComment: Framing only\n\n"
		"QUJDRA==\n=QUJD\n-----END PGP PUBLIC KEY BLOCK-----\n";
	assert (PublicArmor (block));
	assert (PublicArmor (Replace (block, "QUJDRA==", "QUJ\r\nDRA=\r\n=")));
	assert (PublicArmor (Replace (block, "=QUJD\n", "")));
	assert (!PublicArmor (block + block));
	assert (!PublicArmor (Replace (block, "PGP PUBLIC", "PGP PRIVATE")));
	assert (!PublicArmor (Replace (block, "Comment: Framing only", "X: Invalid")));
	for (const auto * body : { "", "AB", "QUJDRB==", "QUJ=", "====", "RA==\nQUJD", "QUJD\n=ABCD" })
		assert (!PublicArmor (Replace (block, "QUJDRA==", body)));
	for (const auto * checksum : { "=QUJ=", "=QUJ", "=QUJD\nQUJD", "=QUJD\n=QUJD" })
		assert (!PublicArmor (Replace (block, "=QUJD\n", std::string (checksum) + "\n")));
}

void ImportAccounting ()
{
	constexpr std::string_view single = "1 0 0 0 0 0 0 0 0 0 0 0 0 0 0";
	ImportPreview preview;
	preview.Observe ("KEY_CONSIDERED", { });
	assert (!preview.Accepted ());
	preview.Observe ("IMPORT_RES", single);
	assert (preview.Accepted ());
	preview.Observe ("IMPORT_RES", single);
	assert (!preview.Accepted ());
	for (size_t field = 0; field < 15; ++field)
	{
		// Additional blocks, a private key, an attempted write
		// or a skipped item each invalidate the entire preview.
		auto totals = std::string (single);
		totals[2 * field] = field ? '1' : '2';
		ImportPreview extra;
		extra.Observe ("IMPORT_RES", totals);
		assert (!extra.Accepted ());
	}
	for (const auto * totals : { "", "0", "1 0", "1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0", "1 0 -1" })
	{
		ImportPreview malformed;
		malformed.Observe ("IMPORT_RES", totals);
		assert (!malformed.Accepted ());
	}
	for (const auto * status : { "ERROR", "FAILURE", "IMPORT_PROBLEM", "IMPORT_OK", "BADARMOR", "NODATA" })
	{
		ImportPreview failed;
		failed.Observe (status, { });
		failed.Observe ("IMPORT_RES", single);
		assert (!failed.Accepted ());
	}
}

void CanonicalText ()
{
	// Each base64 line consumes 57 bytes, including normalized
	// CRLF pairs that may straddle two separate input chunks.
	for (const auto prefix : { 55u, 56u, 57u, 112u, 113u, 114u })
		for (const auto * suffix : { "", ".\nFrom test \n" })
		{
			Fake fake;
			auto letter = Letter ();
			letter.attachments.clear ();
			letter.body = std::string (prefix, 'x') + "\n" + suffix;
			const auto submission = Protect (fake, "Writer", letter, { Mode::Sign, Author, { } });
			const auto opened = Open (fake, submission.data);
			assert (opened.entity == fake.entity);
			const auto split = opened.entity.find ("\r\n\r\n");
			assert (split != opened.entity.npos);
			const auto encoded = std::string_view (opened.entity).substr (split + 4);
			auto canonical = std::string (prefix, 'x') + "\r\n";
			if (*suffix) canonical += ".\r\nFrom test \r\n";
			std::string expected;
			detail::AppendLines (expected, canonical);
			assert (encoded == expected);
			const auto decoded = detail::Decode (encoded, "base64");
			assert (decoded && *decoded == canonical);
		}
}

void RoundTrip ()
{
	const auto letter = Letter ();
	const auto plain = detail::Prepare ("Writer", letter);
	const auto entity = plain.data.substr (plain.entityOffset);
	assert (entity.starts_with ("Content-Type: multipart/mixed;") && entity.ends_with ("\r\n"));
	const auto ordinary = Message::Parse (plain.data);
	assert (ordinary && ordinary->protectedMime.empty ());
	for (const auto mode : { Mode::Sign, Mode::Encrypt, Mode::SignEncrypt })
	{
		Fake fake;
		Plan plan;
		plan.mode = mode;
		if (Signs (mode)) plan.signer = Author;
		else fake.signature = { };
		if (Encrypts (mode)) plan.recipients = Readers;
		auto submission = Protect (fake, "Writer", letter, plan);
		auto & wire = submission.data;
		assert (fake.entity == entity && fake.entity.find ("Blind") == entity.npos);
		assert (fake.signer.account == plan.signer.account && fake.signer.fingerprint == plan.signer.fingerprint);
		assert (submission.recipients == plain.recipients && submission.recipients.back () == "Blind");
		assert (wire.find ("Blind") == wire.npos && wire.find ("Bcc:") == wire.npos);
		assert (wire.find ("Synthetic") == wire.npos && wire.find ("\r\n.") == wire.npos);
		assert (wire.substr (0, submission.entityOffset).ends_with ("\r\nMIME-Version: 1.0\r\n"));
		if (mode == Mode::Sign)
		{
			assert (fake.signs == 1 && !fake.encryptions);
			assert (wire.find (entity + "\r\n--=_pgp_part\r\n") != wire.npos);
			assert (wire.find (SignatureBlock) != wire.npos);
		}
		else
		{
			assert (!fake.signs && fake.encryptions == 1 && fake.recipients.size () == Readers.size ());
			for (size_t i = 0; i < Readers.size (); ++i)
			{
				assert (fake.recipients[i].account == Readers[i].account);
				assert (fake.recipients[i].fingerprint == Readers[i].fingerprint);
			}
			assert (wire.find (MessageBlock) != wire.npos && wire.find (entity) == wire.npos);
			assert (wire.find ("file.bin") == wire.npos && wire.find ("multipart/signed") == wire.npos);
		}
		auto message = Message::Parse (wire);
		assert (message && message->protectedMime == wire && message->subject == "Public");
		for (const auto & attachment : message->attachments)
			assert (attachment.contentType != "application/pgp-signature"
				&& attachment.contentType != "application/pgp-encrypted");
		assert (message->attachments.size () == (mode == Mode::Sign ? 1u : 0u));
		wire.clear ();
		const auto opened = Open (fake, message->protectedMime);
		message->ClearContent ();
		assert (message->body.empty () && message->attachments.empty () && message->protectedMime.empty ());
		assert (message->subject == "Public" && !message->htmlProjection);
		assert (opened.entity == entity && opened.signature.fingerprint == plan.signer.fingerprint);
		assert (!opened.signature.trusted);
		assert (fake.checks == (mode == Mode::Sign ? 1u : 0u));
		assert (fake.decryptions == (Encrypts (mode) ? 1u : 0u));
		const auto parsed = Message::Parse (opened.entity);
		assert (parsed && parsed->body == letter.body && parsed->from.empty () && parsed->subject.empty ());
		assert (parsed->attachments.size () == 1 && parsed->attachments.front ().data == letter.attachments.front ().data);
	}
}

void EmptyFields ()
{
	Outgoing blank;
	blank.to = "To";
	const auto plain = detail::Prepare ("Writer", blank);
	assert (plain.data.find ("\r\nSubject:\r\nMIME-Version: 1.0\r\n") != plain.data.npos);
	const auto entity = plain.data.substr (plain.entityOffset);
	for (const auto mode : { Mode::Sign, Mode::Encrypt, Mode::SignEncrypt })
	{
		Fake fake;
		Plan plan;
		plan.mode = mode;
		if (Signs (mode)) plan.signer = Author;
		else fake.signature = { };
		if (Encrypts (mode)) plan.recipients = { { "To", std::string (40, 'B') } };
		auto submission = Protect (fake, "Writer", blank, plan);
		assert (fake.entity == entity);
		auto message = Message::Parse (submission.data);
		assert (message && message->subject.empty ());
		const auto opened = Open (fake, message->protectedMime);
		assert (opened.entity == entity);
		const auto parsed = Message::Parse (opened.entity);
		assert (parsed && parsed->body.empty () && parsed->subject.empty ());
	}
}

void PlanFailures ()
{
	Fake fake;
	const auto letter = Letter ();
	const Plan combined { Mode::SignEncrypt, Author, Readers };
	const auto reject = [&] (const Plan & plan)
	{
		assert (Refused ([&] { (void)Protect (fake, "Writer", letter, plan); }));
	};
	reject ({ });
	reject ({ static_cast<Mode> (255), Author, Readers });
	reject ({ Mode::Sign, { }, { } });
	reject ({ Mode::Sign, Author, Readers });
	reject ({ Mode::Encrypt, Author, Readers });
	reject ({ Mode::Encrypt, { "Writer", { } }, Readers });
	reject ({ Mode::SignEncrypt, { "writer", Author.fingerprint }, Readers });
	for (const auto & bad : { std::string (39, 'A'), std::string (41, 'A'), std::string (64, 'G'),
		std::string (40, 'a'), std::string (63, 'A') + "\n" })
	{
		reject ({ Mode::Sign, { "Writer", bad }, { } });
		auto plan = combined;
		plan.recipients.back ().fingerprint = bad;
		reject (plan);
	}
	auto changed = combined;
	changed.recipients.back ().account = "blind";
	reject (changed);
	changed = combined;
	std::swap (changed.recipients.front (), changed.recipients.back ());
	reject (changed);
	changed = combined;
	changed.recipients.pop_back ();
	reject (changed);
	changed = combined;
	changed.recipients.push_back (Author);
	reject (changed);
	assert (!fake.signs && !fake.encryptions);
	fake.refuse = true;
	reject (combined);
	reject ({ Mode::Sign, Author, { } });
	assert (fake.signs == 1 && fake.encryptions == 1);
}

void SignedInput ()
{
	Fake fake;
	// Deliberately omit the signed entity's final line break and
	// include legal transport padding on the actual delimiters.
	fake.entity = "Content-Type: text/plain;\r\n charset=US-ASCII\r\n\r\nexact";
	const auto wire = "Subject: Outside\r\nContent-Type: Multipart/Signed;\r\n"
		" protocol=\"Application/PGP-Signature\"; micalg=\"pgp-sha256\"; boundary=bar\r\n\r\n"
		"Unverified preamble\r\n--bar \t\r\n" + fake.entity + "\r\n--bar\r\n"
		"Content-Type: application/pgp-signature\r\n\r\n" + std::string (SignatureBlock) +
		"\r\n--bar-- \r\nUnverified epilogue\r\n";
	assert (Open (fake, wire).entity == fake.entity);
	assert (Open (fake, Replace (wire, "Outside", "Edited")).entity == fake.entity);
	std::string base64;
	detail::AppendLines (base64, SignatureBlock);
	auto encoded = Replace (wire, SignatureBlock, base64);
	encoded = Replace (encoded, "Content-Type: application/pgp-signature",
		"Content-Type: application/pgp-signature\r\nContent-Transfer-Encoding: base64");
	assert (Open (fake, encoded).entity == fake.entity);
	const auto reject = [&] (const std::string & bad)
	{
		assert (Refused ([&] { (void)Open (fake, bad); }));
	};
	reject (Replace (wire, "exact", "edited"));
	reject (Replace (wire, "exact", "exact\r\n"));
	reject (Replace (wire, "US-ASCII", "us-ascii"));
	reject (Replace (wire, "pgp-sha256", "pgp-sha384"));
	fake.signature.trusted = true;
	assert (Open (fake, wire).signature.trusted);
	fake.signature = { };
	reject (wire);
	fake.signature = { { }, "pgp-sha256", true };
	reject (wire);
	fake.signature = { std::string (40, 'b'), "pgp-sha256", false };
	reject (wire);
	fake.signature = { Author.fingerprint, "pgp-sha256", false };
	fake.refuse = true;
	reject (wire);
	fake.refuse = false;
	const auto before = fake.checks;
	reject (fake.entity);
	reject (Replace (wire, "protocol=", "other="));
	reject (Replace (wire, "\"Application/PGP-Signature\"", "application/pgp-signature"));
	reject (Replace (wire, "Application/PGP-Signature", "application/pgp-encrypted"));
	reject (Replace (wire, "pgp-sha256", "pgp-sha1"));
	reject (Replace (wire, "pgp-sha256", "pgp-sha256,pgp-sha512"));
	reject (Replace (wire, "micalg=", "micalg=pgp-sha512; MICALG="));
	reject (Replace (wire, "boundary=bar", "boundary=bar; boundary*=UTF-8''other"));
	reject (Replace (wire, "boundary=bar", "boundary=bar; Boundary=other"));
	reject (Replace (wire, "boundary=bar", "boundary=" + std::string (71, 'b')));
	reject (Replace (wire, "Subject: Outside", "MIME-Version: 1.0\r\nMIME-Version: 1.0"));
	reject (Replace (wire, "exact", "exact "));
	reject (Replace (wire, "US-ASCII", "US-ASCII\t"));
	reject (Replace (wire, "exact", "ex\nact"));
	reject (Replace (wire, "exact", "ex\ract"));
	reject (Replace (wire, "\r\n--bar\r\n", "\n--bar\r\n"));
	reject (Replace (wire, "--bar--", "--bar\r\nContent-Type: text/plain\r\n\r\nextra\r\n--bar--"));
	reject (Replace (wire, "--bar--", "--bar--more"));
	reject (Replace (wire, "Unverified preamble", "--barconflict"));
	reject (Replace (wire, "Unverified epilogue", "--bar--"));
	reject (Replace (wire, "Unverified epilogue", SignatureBlock));
	reject (Replace (encoded, "Unverified preamble", SignatureBlock));
	reject (Replace (encoded, base64, "TR=="));
	reject (Replace (encoded, "base64", "unknown"));
	reject (Replace (wire, "application/pgp-signature", "application/octet-stream"));
	reject (Replace (wire, "QUJD\r\n=QUJD", "QUJD\r\n=QUJD\r\nQUJD"));
	reject (Replace (wire, SignatureBlock, MessageBlock));
	reject (Replace (wire, SignatureBlock, std::string (SignatureBlock) + std::string (SignatureBlock)));
	reject (wire.substr (0, wire.find ("--bar--")));
	reject (std::string (MaxMessage + 1, 'x'));
	assert (before == fake.checks && !fake.decryptions);

	const auto signedEntity = "Content-Type: text/plain;\r\n charset=US-ASCII\r\n\r\nexact";
	const auto makeEntity = [] (unsigned count)
	{
		std::string value = "Content-Type: multipart/mixed; boundary=inner\r\n\r\n";
		for (unsigned i = 0; i < count; ++i)
			value += "--inner\r\nContent-Type: text/plain\r\n\r\nbody\r\n";
		value += "--inner--";
		return value;
	};
	// The signature leaf shares the 32-part tree budget: 29 content
	// leaves fit with the outer root, content root and signature, while
	// 30 exceed it even though both signed entities are below MaxMessage.
	const auto acceptedParts = Message::Parse (Replace (wire, signedEntity, makeEntity (29)));
	assert (acceptedParts && !acceptedParts->protectedMime.empty ());
	assert (!Message::Parse (Replace (wire, signedEntity, makeEntity (30))));

	const auto nested = "Content-Type: multipart/mixed; boundary=outer\r\n\r\n--outer\r\n"
		+ wire + "\r\n--outer--\r\n";
	const auto ordinary = Message::Parse (nested);
	assert (ordinary && ordinary->protectedMime.empty ());
	reject (nested);
	const auto previous = fake.entity;
	fake.entity = "Content-Type: multipart/mixed; boundary=inner\r\n\r\n--inner\r\n"
		"Content-Type: text/plain\r\n\r\nbody\r\n--inner\r\n"
		"Content-Type: multipart/encrypted; boundary=other\r\n\r\n"
		"--other\r\nContent-Type: text/plain\r\n\r\nnested\r\n--other--\r\n--inner--";
	reject (Replace (wire, previous, fake.entity));
}

void EncryptedInput ()
{
	Fake fake;
	const auto wire = Protect (fake, "Writer", Letter (), { Mode::Encrypt, { }, Readers }).data;
	const auto reject = [&] (const std::string & bad)
	{
		assert (Refused ([&] { (void)Open (fake, bad); }));
	};
	reject (Replace (wire, "Version: 1\r\n", "Version: 2\r\n"));
	reject (Replace (wire, "Version: 1\r\n", "Version: 1\r\nVersion: 1\r\n"));
	reject (Replace (wire, "Content-Type: application/pgp-encrypted", "Content-Type: text/plain"));
	reject (Replace (wire, "application/octet-stream", "application/pgp-signature"));
	reject (Replace (wire, "boundary=", "micalg=pgp-sha256; boundary="));
	reject (Replace (wire, MessageBlock, SignatureBlock));
	reject (Replace (wire, "RA==", "RB=="));
	reject (Replace (wire, "RA==", "RA==\r\n.\r\nMAIL FROM:"));
	reject (Replace (wire, "--=_pgp_part--", "--=_pgp_part\r\n\r\nextra\r\n--=_pgp_part--"));
	assert (!fake.decryptions && !fake.checks);
	auto encoded = Replace (wire, "application/octet-stream",
		"application/octet-stream\r\nContent-Transfer-Encoding: quoted-printable");
	encoded = Replace (encoded, "RA==", "RA=3D=3D");
	encoded = Replace (encoded, "Content-Type: application/pgp-encrypted",
		"Content-Type: application/pgp-encrypted\r\nContent-Transfer-Encoding: quoted-printable");
	encoded = Replace (encoded, "Version: 1\r\n", "Version: =31\r\n");
	assert (Open (fake, encoded).entity == fake.entity);
	fake.refuse = true;
	reject (wire);
	fake.refuse = false;
	fake.signature = { { }, { }, true };
	reject (wire);
	fake.signature = { { }, "pgp-sha256", false };
	reject (wire);
	fake.signature = { Author.fingerprint, "pgp-sha1", true };
	reject (wire);
	fake.signature = { };
	assert (Open (fake, wire).signature.fingerprint.empty ());
	fake.entity = wire;
	reject (wire);
	fake.entity = "Content-Type: text/plain\r\nContent-Type: text/html\r\n\r\ninvalid";
	reject (wire);
	fake.entity = "Content-Type: text/plain; charset=utf-8; charset*=UTF-8''us-ascii\r\n\r\nambiguous";
	reject (wire);
	const std::string alternative = "Content-Type: multipart/alternative; boundary=alt\r\n\r\n"
		"--alt\r\nContent-Type: text/plain\r\n\r\nvisible\r\n"
		"--alt\r\nContent-Type: text/html\r\nContent-Transfer-Encoding: base64\r\n\r\nQQ==\r\n--alt--";
	fake.entity = alternative;
	assert (Open (fake, wire).entity == alternative);
	fake.entity = Replace (alternative, "boundary=alt", "boundary=alt; boundary*0*=UTF-8''other");
	reject (wire);
	fake.entity = Replace (alternative, "QQ==", "QR==");
	reject (wire);
	fake.entity = Replace (alternative, "base64", "unknown");
	reject (wire);
	fake.entity.assign (MaxMessage + 1, 'x');
	reject (wire);
}

void OutputBounds ()
{
	Fake fake;
	const Plan sign { Mode::Sign, Author, { } };
	auto letter = Letter ();
	letter.attachments.assign (MaxEnclosures, Enclosure { "tiny", "x" });
	const auto protect = [&] { return Protect (fake, "Writer", letter, sign); };
	const auto largest = Message::Parse (protect ().data);
	assert (largest && Open (fake, largest->protectedMime).entity == fake.entity);
	fake.detached.micalg = "pgp-sha256\r\nBcc: invalid";
	assert (Refused (protect));
	fake.detached.micalg = "pgp-sha256";
	const auto valid = fake.detached.armor;
	for (const auto & bad : { std::string { }, valid + valid, valid + ".\r\n", std::string (MessageBlock),
		Replace (valid, "QUJD", "x\rbroken"), Replace (valid, "QUJD", ".\nDATA"),
		Replace (valid, "QUJD", std::string (80, 'A')), Replace (valid, "Version:", "Bcc:"),
		Replace (valid, "Version: Synthetic", std::string (MaxHeaderLine + 1, 'X')),
		std::string (MaxMessage + 1, 'A') })
	{
		fake.detached.armor = bad;
		assert (Refused (protect));
	}
	// Well-framed armor can still exceed the submission limit after
	// the public headers, signed entity and delimiters have been added.
	fake.detached.armor = "-----BEGIN PGP SIGNATURE-----\n\n";
	for (size_t i = 0; i < 3300; ++i) fake.detached.armor += std::string (76, 'A') + "\n";
	fake.detached.armor += "-----END PGP SIGNATURE-----\n";
	letter.body.assign (MaxBody, 'x');
	assert (Refused (protect, Reason::TooLarge));
}
}

int main ()
{
	MailboxBindings ();
	PublicKeyFraming ();
	ImportAccounting ();
	CanonicalText ();
	RoundTrip ();
	EmptyFields ();
	PlanFailures ();
	SignedInput ();
	EncryptedInput ();
	OutputBounds ();
}
