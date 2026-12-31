/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional desktop IRC accounts and UI selection authority.
 */

#pragma once

#include "Session.h"
#include "../applications/PrivateStorage.h"
#include "../tui/LineEditor.h"

#include <algorithm>
#include <charconv>
#include <span>
#include <system_error>
#include <utility>

namespace openi2pd::irc
{
using Editor = i2p::tui::LineEditor;
struct Account
{
	std::string name;
	Configuration config;
	std::uint16_t service = 0;
	std::string identity;
	bool connect = false;
};

struct Preferences
{
	static constexpr std::size_t MaxNetworks = 8;
	std::vector<Account> accounts;
	std::string language, socket, create;
	bool external = false;
	Editor::Profile profile = Editor::Profile::Default;

	/// These are local labels. They are never used as hostnames.
	static bool Label (std::string_view value)
	{
		return !value.empty () && value.size () <= 20 && !value.starts_with ('-')
			&& value.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
				== value.npos;
	}

	static bool Port (std::string_view text, std::uint16_t & value)
	{
		if (text.empty () || text.size () > 5 || (text.starts_with ('0') && text.size () != 1)) return false;
		const auto end = text.data () + text.size ();
		const auto parsed = std::from_chars (text.data (), end, value);
		return parsed.ec == std::errc { } && parsed.ptr == end;
	}

	static std::optional<Preferences> Parse (std::span<const std::string_view> args)
	{
		Preferences prefs;
		bool keymap = false;
		for (std::size_t i = 0; i < args.size (); ++i)
		{
			const auto arg = args[i];
			const auto next = [&] () -> std::string_view
			{
				if (i >= args.size () || ++i >= args.size ()) return { };
				return args[i];
			};
			if (arg == "--network")
			{
				if (prefs.accounts.size () == MaxNetworks || args.size () - i <= 5) return { };
				Account account;
				account.name = next ();
				account.config.destination = next ();
				if (!Label (account.name) || !Port (next (), account.config.port)
					|| !Port (next (), account.service)) return { };
				account.config.nick = next ();
				if (!Valid (account.config)) return { };
				for (const auto & existing : prefs.accounts)
					if (Equal (account.name, existing.name, CaseMap::Ascii)
						|| existing.config.port == account.config.port) return { };
				prefs.accounts.push_back (std::move (account));
			}
			else if (arg == "--trust-external-tunnel" && !prefs.external && prefs.socket.empty ())
				prefs.external = true;
			else if (arg == "--socket" && !prefs.external && prefs.socket.empty ())
			{
				prefs.socket = next ();
				if (!i2p::app::IsAbsoluteLocalPath (prefs.socket) || !IsText (prefs.socket)) return { };
			}
			else if (arg == "--lang" && prefs.language.empty ())
			{
				prefs.language = next ();
				if (prefs.language.empty () || prefs.language.size () > 20 || !IsText (prefs.language)) return { };
			}
			else if (arg == "--keymap" && !keymap)
			{
				keymap = true;
				const auto profile = next ();
				if (profile == "vi") prefs.profile = Editor::Profile::Vi;
				else if (profile == "emacs") prefs.profile = Editor::Profile::Emacs;
				else if (profile != "default") return { };
			}
			else if (arg == "--create-identity" && prefs.create.empty ())
			{
				prefs.create = next ();
				if (!Label (prefs.create)) return { };
			}
			else
			{
				if (prefs.accounts.empty ()) return { };
				auto & account = prefs.accounts.back ();
				if (arg == "--join")
				{
					account.config.channels.emplace_back (next ());
					if (!Valid (account.config)) return { };
				}
				else if (arg == "--connect" && !account.connect) account.connect = true;
				else if (arg == "--reconnect" && !account.config.reconnect) account.config.reconnect = true;
				else if (arg == "--alt-nick" && account.config.altNick.empty ())
				{
					account.config.altNick = next ();
					if (!Valid (account.config)) return { };
				}
				else if (arg == "--otr-profile" && account.identity.empty ())
				{
					const auto profile = next ();
					if (!i2p::app::IsAbsoluteLocalPath (profile) || profile.size () > 1024
						|| !IsText (profile))
						return { };
					for (const auto & existing : prefs.accounts)
						if (!existing.identity.empty ()
							&& i2p::app::PathsOverlap (existing.identity, profile)) return { };
					account.identity = profile;
				}
				else return { };
			}
		}
		if (prefs.accounts.empty ()) return { };
		if (!prefs.create.empty ())
		{
			const auto & account = prefs.accounts.front ();
			if (prefs.accounts.size () != 1 || account.name != prefs.create || account.identity.empty ()
				|| account.connect || account.config.reconnect || !account.config.channels.empty ()
				|| !account.config.altNick.empty () || prefs.external || !prefs.socket.empty ()) return { };
		}
		return prefs;
	}
};

/// Bind every submitted line to the destination and policy displayed
/// when editing began. A later selection or authentication change must
/// never redirect text already in the editor or queued for processing.
struct Selection
{
	std::size_t network = 0;
	std::uint64_t epoch = 0, serial = 0;
	std::string nick, target;
	Phase phase = Phase::Offline;
	Privacy policy = Privacy::RequireOtr;
	CaseMap mapping = CaseMap::Rfc1459;
	Security protection = Security::Unavailable;
	std::string fingerprint;

	bool operator== (const Selection &) const = default;

	static Selection Capture (std::size_t index, const Session & session)
	{
		Selection result;
		result.network = index;
		result.epoch = session.Epoch ();
		result.serial = session.SelectionSerial ();
		result.nick = session.Nick ();
		result.target = session.Target ();
		result.phase = session.State ();
		result.policy = session.Config ().privacy;
		result.mapping = session.Mapping ();
		if (IsPrivatePeer (result.target))
		{
			result.protection = session.Protection (result.target);
			result.fingerprint = session.Fingerprint (result.target);
		}
		return result;
	}
};

enum class Review { None, Policy, Verify, Untrust, Smp, Invalid };

/// Trust changes apply to the active peer only. Require a fingerprint
/// supplied independently by the operator. Do not turn the displayed
/// fingerprint into an automatic trust command or a completion.
inline Review RequiredReview (const Selection & selection, std::string_view line)
{
	if (ReservedInput (line)) return Review::Invalid;
	if (!line.starts_with ('/')) return Review::None;
	line.remove_prefix (1);
	if (Fold (TakeWord (line)) != "otr") return Review::None;
	const auto arguments = line;
	const auto verb = Fold (TakeWord (line));
	if (verb == "policy" && !line.empty ())
	{
		if (line == "block" || line == "plain" || line == "manual" || line == "opportunistic"
			|| line == "required" || line == "verified") return Review::Policy;
		return Review::Invalid;
	}
	// Starting a private exchange from a public channel would leave
	// the next ordinary line aimed at that channel.
	if (verb == "start" || verb == "refresh" || verb == "stop" || verb == "cancel")
	{
		if (!IsPrivatePeer (selection.target) || (!line.empty () && !Equal (line, selection.target, selection.mapping)))
			return Review::Invalid;
		return Review::None;
	}
	if (verb == "smp")
	{
		if (!IsPrivatePeer (selection.target) || selection.fingerprint.empty ()
			|| !Session::ValidSmpSecret (Session::SmpSecret (arguments)))
			return Review::Invalid;
		return Review::Smp;
	}
	if (verb == "smp-abort")
	{
		if (!IsPrivatePeer (selection.target) || !line.empty ()) return Review::Invalid;
		return Review::None;
	}
	const bool verify = verb == "verify" || verb == "trust";
	if (verify || verb == "untrust")
	{
		if (!IsPrivatePeer (selection.target) || selection.fingerprint.empty ()) return Review::Invalid;
		if (verify) return line == selection.fingerprint ? Review::Verify : Review::Invalid;
		return line.empty () ? Review::Untrust : Review::Invalid;
	}
	return Review::None;
}

/// Complete a unique candidate. Ambiguous input is left intact.
inline std::optional<std::string> Completion (std::string_view line, CaseMap mapping,
	const std::vector<Member> & members, const std::vector<std::string> & channels)
{
	if (line.empty () || line.size () >= MaxLine || ReservedInput (line)) return { };
	const auto start = line.find_last_of (' ') + 1;
	// A member name must never complete an OTR trust operand.
	if (start)
	{
		auto rest = line;
		if (Equal (TakeWord (rest), "/otr", CaseMap::Ascii)) return { };
	}
	const auto token = line.substr (start);
	if (token.empty ()) return { };
	std::string_view found;
	bool ambiguous = false;
	const auto consider = [&] (std::string_view value)
	{
		if (!Equal (value.substr (0, token.size ()), token, mapping)) return;
		if (found.empty ()) found = value;
		else ambiguous = true;
	};
	if (!start && token.starts_with ('/'))
	{
		for (const auto * command : { "/connect", "/disconnect", "/reconnect", "/network", "/server",
			"/join", "/part", "/quit", "/nick", "/msg", "/query", "/notice", "/me", "/topic", "/names",
			"/list", "/who", "/whois", "/whowas", "/away", "/back", "/invite", "/kick", "/mode", "/op",
			"/deop", "/voice", "/devoice", "/ban", "/unban", "/ignore", "/unignore", "/clear", "/close",
			"/search", "/switch", "/help", "/otr" })
			consider (command);
	}
	else if (token.starts_with ('#') || token.starts_with ('&'))
		for (const auto & channel : channels) consider (channel);
	else
		for (const auto & member : members) consider (member.nick);
	if (found.empty () || ambiguous || start + found.size () + 1 > MaxLine) return { };
	std::optional<std::string> completed (std::in_place);
	completed->reserve (MaxLine);
	completed->append (line.substr (0, start)).append (found).append (" ");
	return completed;
}
}
