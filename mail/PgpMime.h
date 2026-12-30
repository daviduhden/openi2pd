/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded PGP/MIME for the optional mail client.
 */

#pragma once

#include "OpenPgp.h"
#include "Smtp.h"
#include "../libi2pd/Modern.h"
#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <openssl/crypto.h>

namespace i2p::mail::pgp
{
namespace mime
{
	inline void Check (bool valid) { Require (valid, Reason::Protection); }

	inline bool Digest (std::string_view name)
	{
		return name == "pgp-sha256" || name == "pgp-sha384" || name == "pgp-sha512";
	}

	// Compare every binding with the newly prepared SMTP envelope,
	// including blind copies. A plain send has its own entry point.
	inline void CheckPlan (const Plan & plan, std::string_view sender, const detail::Submission & plain)
	{
		Check (Signs (plan.mode) || Encrypts (plan.mode));
		if (Signs (plan.mode))
			Check (plan.signer.account == sender && Fingerprint (plan.signer.fingerprint));
		else
			Check (plan.signer.account.empty () && plan.signer.fingerprint.empty ());
		Check (plan.recipients.size () == (Encrypts (plan.mode) ? plain.recipients.size () : 0));
		for (size_t i = 0; i < plan.recipients.size (); ++i)
			Check (plan.recipients[i].account == plain.recipients[i] && Fingerprint (plan.recipients[i].fingerprint));
	}

	/// Require one complete ASCII armor block. Drop unauthenticated
	/// armor metadata and normalize line endings only on the armor.
	/// The provider checks all OpenPGP packets and their integrity.
	inline std::string Armor (std::string_view input, bool signature)
	{
		Check (input.size () <= MaxMessage);
		const auto read = [&]
		{
			Check (!input.empty ());
			const auto end = input.find ('\n');
			auto line = input.substr (0, end);
			if (end != input.npos && line.ends_with ('\r')) line.remove_suffix (1);
			input.remove_prefix (end == input.npos ? input.size () : end + 1);
			Check (line.size () <= MaxHeaderLine && !line.starts_with ('.')
				&& std::ranges::all_of (line, [] (char c) { return c >= ' ' && c <= '~'; }));
			return line;
		};
		const std::string_view begin = signature ? "-----BEGIN PGP SIGNATURE-----" : "-----BEGIN PGP MESSAGE-----";
		const std::string_view finish = signature ? "-----END PGP SIGNATURE-----" : "-----END PGP MESSAGE-----";
		Check (read () == begin);
		for (size_t count = 0; ; ++count)
		{
			const auto header = read ();
			if (detail::Trim (header).empty ()) break;
			Check (count < MaxHeaderLines && (header.starts_with ("Version: ") || header.starts_with ("Comment: ")
				|| header.starts_with ("Charset: ")));
		}
		std::string result (begin);
		result += "\r\n\r\n";
		ArmorBody payload;
		for (;;)
		{
			const auto line = read ();
			if (line == finish) break;
			Check (payload.Append (line));
			Check (line.size () + 2 <= MaxMessage - result.size ());
			result.append (line).append ("\r\n");
		}
		Check (input.empty () && payload.Complete () && finish.size () + 2 <= MaxMessage - result.size ());
		result.append (finish).append ("\r\n");
		return result;
	}

	// POP3 and IMAP supply CRLF wire bytes. Reject ambiguous line
	// endings and retain the signed part exactly as received.
	inline void CheckLines (std::string_view wire, bool signedData)
	{
		Check (!wire.empty () && wire.size () <= MaxMessage);
		while (!wire.empty ())
		{
			const auto end = wire.find ("\r\n");
			const auto line = wire.substr (0, end);
			Check (line.size () <= MaxHeaderLine && std::ranges::all_of (line, [signedData] (unsigned char c)
				{ return c == '\t' || (c >= 32 && c != 127 && (!signedData || c < 128)); }));
			if (signedData) Check (!line.ends_with (' ') && !line.ends_with ('\t'));
			if (end == wire.npos) break;
			wire.remove_prefix (end + 2);
		}
	}

	inline detail::HeaderBlock ReadHeaders (std::string_view & data)
	{
		const auto split = data.find ("\r\n\r\n");
		detail::HeaderBlock fields;
		Check (split <= MaxHeaderBlock
			&& detail::ParseHeaderBlock (data.substr (0, split + 2), true, fields, nullptr, true) && fields.hasType);
		data.remove_prefix (split + 4);
		return fields;
	}

	inline void CheckEntity (std::string_view entity, const Signature & signature, bool detached)
	{
		if (signature.fingerprint.empty ())
			Check (!detached && signature.micalg.empty () && !signature.trusted);
		else
			Check (Fingerprint (signature.fingerprint) && Digest (signature.micalg));
		if (!detached) CheckLines (entity, !signature.fingerprint.empty ());
		auto parsed = Message::Parse (entity, Message::Context::ProtectedEntity);
		Check (parsed.has_value ());
		parsed->ClearContent ();
	}

	// A provider error has no SMTP status or printable diagnostics.
	inline auto Invoke (auto operation)
	{
		try { return operation (); }
		catch (...) { throw Failure { Reason::Protection }; }
	}
}

/// RFC 3156 sections 4, 5 and 6.2. The envelope including the
/// subject remains public. Only the exact prepared entity is protected.
/// Borrow the worker's provider synchronously and return an owning
/// submission. Any failed protection step throws without sending.
inline detail::Submission Protect (Provider & provider, std::string_view sender, const Outgoing & outgoing,
	const Plan & plan)
{
	auto plain = detail::Prepare (sender, outgoing);
	const auto clear = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (plain.data.data (), plain.data.size ()); });
	mime::CheckPlan (plan, sender, plain);
	const auto entity = std::string_view (plain.data).substr (plain.entityOffset);
	detail::Submission submission { plain.data.substr (0, plain.entityOffset), std::move (plain.recipients),
		plain.entityOffset };
	auto & wire = submission.data;
	auto clearWire = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (wire.data (), wire.size ()); });
	std::string block;
	// The fixed outer boundary cannot start a base64 line, a prepared
	// mixed delimiter or an armor line. Keep the extra delimiter CRLF
	// separate from any final CRLF belonging to the signed entity.
	if (plan.mode == Mode::Sign)
	{
		const auto detached = mime::Invoke ([&] { return provider.Sign (entity, plan.signer); });
		mime::Check (mime::Digest (detached.micalg));
		wire += "Content-Type: multipart/signed;\r\n protocol=\"application/pgp-signature\";\r\n micalg=";
		wire += detached.micalg;
		wire += "; boundary=\"=_pgp_part\"\r\n\r\n--=_pgp_part\r\n";
		wire += entity;
		wire += "\r\n--=_pgp_part\r\nContent-Type: application/pgp-signature\r\n\r\n";
		block = mime::Armor (detached.armor, true);
	}
	else
	{
		const auto armor = mime::Invoke ([&]
			{ return provider.Encrypt (entity, plan.recipients, Signs (plan.mode) ? &plan.signer : nullptr); });
		wire += "Content-Type: multipart/encrypted;\r\n protocol=\"application/pgp-encrypted\";\r\n"
			" boundary=\"=_pgp_part\"\r\n\r\n--=_pgp_part\r\nContent-Type: application/pgp-encrypted\r\n\r\n"
			"Version: 1\r\n\r\n--=_pgp_part\r\nContent-Type: application/octet-stream\r\n\r\n";
		block = mime::Armor (armor, false);
	}
	constexpr std::string_view closing = "\r\n--=_pgp_part--\r\n";
	Require (wire.size () + block.size () + closing.size () <= MaxMessage, Reason::TooLarge);
	wire.append (block).append (closing);
	mime::Check (wire.find ("\r\n.") == wire.npos);
	clearWire.dismiss ();
	return submission;
}

/// Open exactly one top-level PGP/MIME envelope. Only return a
/// detached signer after verification over the unmodified first part.
/// A combined signature, when present, is verified by Decrypt.
/// Borrow both arguments for the call. Return an owning entity or
/// throw Failure on malformed, ambiguous or unsupported input.
inline Opened Open (Provider & provider, std::string_view wire)
{
	mime::CheckLines (wire, false);
	const auto outer = mime::ReadHeaders (wire);
	mime::Check (detail::PgpEnvelope (outer)
		&& (outer.encoding.empty () || outer.encoding == "7bit" || outer.encoding == "8bit"));
	const auto & params = outer.typeParams;
	const bool detached = outer.type == "multipart/signed";
	mime::Check (params.size () == (detached ? 3u : 2u) && (!detached || params.contains ("micalg")));
	const auto pair = detail::SecurityParts (wire, params.at ("boundary"));
	mime::Check (pair.has_value ());
	auto [first, second] = *pair;
	const auto payload = mime::ReadHeaders (second);
	mime::Check (payload.type == (detached ? "application/pgp-signature" : "application/octet-stream"));
	// Ignore explanatory MIME preambles and epilogues but never
	// select one of several competing armor blocks.
	const auto outside = [] (std::string_view bytes)
		{ return bytes.find ("-----BEGIN PGP ") == bytes.npos && bytes.find ("-----END PGP ") == bytes.npos; };
	const auto offset = static_cast<size_t> (second.data () - wire.data ());
	mime::Check (outside (wire.substr (0, offset)) && outside (wire.substr (offset + second.size ())));
	const auto encoded = detail::Decode (second, payload.encoding);
	mime::Check (encoded.has_value ());
	const auto armor = mime::Armor (*encoded, detached);
	if (detached)
	{
		const auto micalg = detail::Lower (params.at ("micalg"));
		mime::Check (mime::Digest (micalg));
		mime::CheckLines (first, true);
		auto signature = mime::Invoke ([&] { return provider.Verify (first, armor); });
		mime::Check (signature.micalg == micalg);
		mime::CheckEntity (first, signature, true);
		return { std::string (first), std::move (signature) };
	}
	const auto version = mime::ReadHeaders (first);
	mime::Check (version.type == "application/pgp-encrypted");
	const auto control = detail::Decode (first, version.encoding);
	mime::Check (control && (*control == "Version: 1" || *control == "Version: 1\r\n"));
	auto result = mime::Invoke ([&] { return provider.Decrypt (armor); });
	auto clear = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (result.entity.data (), result.entity.size ()); });
	mime::CheckEntity (result.entity, result.signature, false);
	clear.dismiss ();
	return result;
}
}
