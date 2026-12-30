/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: account-scoped public OpenPGP operations for the optional mail client.
 */

#pragma once

#include "Mime.h"
#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace i2p::mail::pgp
{
inline constexpr size_t MaxKeys = 64;
inline constexpr size_t MaxKeyBytes = 128 * 1024;

enum class Mode { Plain, Sign, Encrypt, SignEncrypt };

inline bool Signs (Mode mode) { return mode == Mode::Sign || mode == Mode::SignEncrypt; }
inline bool Encrypts (Mode mode) { return mode == Mode::Encrypt || mode == Mode::SignEncrypt; }

inline bool Fingerprint (std::string_view value)
{
	return (value.size () == 40 || value.size () == 64)
		&& value.find_first_not_of ("0123456789ABCDEF") == value.npos;
}

/// GPGME folds the local part in its address field and can extract
/// the first of several bracketed addresses. Require agreement with
/// the complete original UID, preserving the local part's case.
inline bool MatchesMailbox (std::string_view account, std::string_view uid, std::string_view address)
{
	if (!Account (account) || uid.size () > MaxHeaderValue) return false;
	if (const auto start = uid.find ('<'); start != uid.npos)
	{
		const auto label = uid.substr (0, start);
		if (!uid.ends_with ('>') || (!label.empty () && !label.ends_with (' '))
			|| label.find_first_of ("@>\\\"(),:;[]") != label.npos || Display (label, false) != label)
			return false;
		uid.remove_prefix (start + 1);
		uid.remove_suffix (1);
	}
	constexpr std::string_view domain = "@mail.i2p";
	return uid.size () == account.size () + domain.size () && uid.starts_with (account)
		&& detail::Lower (uid.substr (account.size ())) == domain && detail::Lower (uid) == address;
}

/// Check radix-64 framing across arbitrary line breaks. Retain only
/// the last quartet. GPGME checks the actual OpenPGP packets.
class ArmorBody final
{
	std::array<char, 4> m_Last { };
	size_t m_Size = 0;
	bool m_Padded = false, m_Checksum = false;

public:
	bool Complete () const
	{
		return m_Size && !(m_Size % 4) && detail::CanonicalBase64 ({ m_Last.data (), m_Last.size () });
	}

	bool Append (std::string_view line)
	{
		if (m_Checksum || line.empty () || line.size () > 76) return false;
		if (line.starts_with ('=') && line.size () == 5 && !(m_Size % 4))
		{
			m_Checksum = true;
			return Complete () && line.find ('=', 1) == line.npos && detail::CanonicalBase64 (line.substr (1));
		}
		constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
		if (line.find_first_not_of (alphabet) != line.npos) return false;
		for (char c : line)
		{
			if (c == '=') m_Padded = true;
			else if (m_Padded) return false;
			m_Last[m_Size++ % 4] = c;
		}
		return true;
	}
};

// An envelope check for IPC and file selection. GPGME must independently
// identify and list one public key before any persistent import.
inline bool PublicArmor (std::string_view value)
{
	constexpr std::string_view begin = "-----BEGIN PGP PUBLIC KEY BLOCK-----";
	constexpr std::string_view end = "-----END PGP PUBLIC KEY BLOCK-----";
	if (value.size () > MaxKeyBytes || !value.starts_with (begin)) return false;
	bool headers = true;
	ArmorBody payload;
	size_t count = 0;
	while (!value.empty ())
	{
		const auto lineEnd = value.find ('\n');
		auto line = value.substr (0, lineEnd);
		if (lineEnd != value.npos && line.ends_with ('\r')) line.remove_suffix (1);
		value.remove_prefix (lineEnd == value.npos ? value.size () : lineEnd + 1);
		if (line.size () > MaxHeaderLine || !std::ranges::all_of (line, [] (char c) { return c >= ' ' && c <= '~'; }))
			return false;
		if (!count++)
		{
			if (line != begin) return false;
			continue;
		}
		if (headers)
		{
			if (line.empty ()) headers = false;
			else if (count > 32 || !(line.starts_with ("Version: ") || line.starts_with ("Comment: "))) return false;
			continue;
		}
		if (line == end) return value.empty () && payload.Complete ();
		if (!payload.Append (line)) return false;
	}
	return false;
}

/// GnuPG's documented IMPORT_RES covers blocks that a key listing
/// can omit, including separate revocations. A dry listing of one
/// public certificate considers one key and changes nothing. Require
/// all 15 counters, including the secret and skipped-key counts.
/// The synchronous status callback never retains a provider string.
class ImportPreview final
{
	bool m_Seen = false, m_Failed = false;

	static bool Single (std::string_view totals) noexcept
	{
		if (totals.size () > MaxHeaderLine) return false;
		for (unsigned field = 0; field < 15; ++field)
		{
			totals = detail::Trim (totals);
			const auto token = totals.substr (0, totals.find_first_of (" \t"));
			if (token != (field ? "0" : "1")) return false;
			totals.remove_prefix (token.size ());
		}
		return detail::Trim (totals).empty ();
	}

public:
	void Observe (std::string_view status, std::string_view value) noexcept
	{
		if (status == "IMPORT_RES")
		{
			if (m_Seen || !Single (value)) m_Failed = true;
			m_Seen = true;
		}
		else if (status.starts_with ("IMPORT") || status == "ERROR" || status == "FAILURE"
			|| status == "BADARMOR" || status == "NODATA" || status == "UNEXPECTED")
			m_Failed = true;
	}

	bool Accepted () const noexcept { return m_Seen && !m_Failed; }
};

// Account is the exact local part of an address at mail.i2p. The
// provider must recheck the mailbox and capabilities at point of use.
struct Binding
{
	std::string account;
	std::string fingerprint;
};

struct Key
{
	std::string fingerprint;
	bool sign = false, encrypt = false, trusted = false;
	bool revoked = false, expired = false, disabled = false, invalid = false;

	bool Usable (bool signing) const noexcept
	{
		return Fingerprint (fingerprint) && !revoked && !expired && !disabled && !invalid && trusted
			&& (signing ? sign : encrypt);
	}
};

struct Plan
{
	Mode mode = Mode::Plain;
	Binding signer;
	std::vector<Binding> recipients;
};

struct Detached
{
	std::string armor;
	std::string micalg;
};

/// The primary fingerprint identifies a key, not the sender field.
/// An empty fingerprint means the content has no verified signature.
struct Signature
{
	std::string fingerprint;
	std::string micalg;
	bool trusted = false;
};

struct Opened
{
	std::string entity;
	Signature signature;
};

/// One worker owns one provider and one account during an operation.
/// Only public key exports and message payloads cross the interface.
/// No file operand, private key, passphrase or networking callback.
class Provider
{
public:
	virtual ~Provider () = default;
	virtual std::vector<Key> Keys (std::string_view account) = 0;
	virtual Key Inspect (std::string_view publicArmor) = 0;
	virtual void Import (std::string_view publicArmor, std::string_view fingerprint) = 0;
	virtual std::string Export (std::string_view fingerprint) = 0;
	virtual Detached Sign (std::string_view entity, const Binding & signer) = 0;
	virtual std::string Encrypt (std::string_view entity, std::span<const Binding> recipients,
		const Binding * signer) = 0;
	virtual Signature Verify (std::string_view entity, std::string_view signature) = 0;
	virtual Opened Decrypt (std::string_view ciphertext) = 0;
};

#if defined(I2PD_HAVE_OPENPGP)
std::unique_ptr<Provider> LocalProvider (std::string_view root, std::string_view account, std::stop_token stop);
#endif
}
