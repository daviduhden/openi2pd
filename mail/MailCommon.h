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
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <openssl/crypto.h>

namespace i2p::mail
{
inline constexpr size_t MaxLine = 2048;
inline constexpr size_t MaxRecipients = 32;

enum class Service
{
	POP3,
	SMTP,
	IMAP
};

/// Caller-visible outcomes carry no server text or credentials.
/// DeliveryUnknown requires a manual check before resubmission.
enum class Reason
{
	Protocol,
	InvalidInput,
	Authentication,
	Unsupported,
	TooLarge,
	Recipient,
	UnsafeReplyAll,
	Rejected,
	DeliveryUnknown,
	Stale,
	Protection
};

struct Failure
{
	Reason reason = Reason::Protocol;
	// Only a complete, well-formed 4yz or 5yz rejection can carry a
	// status code. A missing reply never authorizes an automatic retry.
	unsigned smtpCode = 0;
	bool Temporary () const noexcept { return smtpCode >= 400 && smtpCode < 500; }
	bool Permanent () const noexcept { return smtpCode >= 500 && smtpCode < 600; }
};

inline void Require (bool condition, Reason reason = Reason::Protocol)
{
	if (!condition) throw Failure { reason };
}

/// Fixed storage keeps password input and AUTH responses from
/// moving through stale string allocations. Views borrow it.
struct Secret
{
	// SASL PLAIN at the account and password ceilings needs 194
	// octets, then 260 base64 characters and the EVP terminator.
	std::array<char, 261> bytes { };
	size_t used = 0;
	Secret () = default;
	Secret (const Secret &) = delete;
	Secret & operator= (const Secret &) = delete;
	~Secret () { OPENSSL_cleanse (bytes.data (), bytes.size ()); }
	std::string_view View () const
	{
		Require (used <= bytes.size (), Reason::InvalidInput);
		return { bytes.data (), used };
	}
};

inline bool Account (std::string_view name)
{
	return !name.empty () && name.size () <= 64 && !name.starts_with ('.') && !name.ends_with ('.')
		&& name.find ("..") == name.npos
		&& name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == name.npos;
}

inline void Credentials (std::string_view name, std::string_view password)
{
	Require (Account (name) && !password.empty () && password.size () <= 128
			&& std::all_of (password.begin (), password.end (), [] (char c) { return c >= 32 && c <= 126; }),
		Reason::InvalidInput);
}

/// Channel::Line strips CRLF. Enforce the same byte and framing
/// limits for every adapter, including scripted channels.
template <class Channel> std::string ReadLine (Channel & channel)
{
	auto line = channel.Line ();
	Require (line.size () <= MaxLine && line.find ('\0') == line.npos && line.find ('\r') == line.npos
		&& line.find ('\n') == line.npos);
	return line;
}

inline std::optional<size_t> ParseUnsigned (std::string_view data)
{
	if (data.empty ()) return std::nullopt;
	size_t value { };
	const auto parsed = std::from_chars (data.data (), data.data () + data.size (), value);
	if (parsed.ec != std::errc { } || parsed.ptr != data.data () + data.size ()) return std::nullopt;
	return value;
}
}
