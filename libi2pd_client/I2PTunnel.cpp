/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PTunnel.
 *
 * Implements TCP client and server tunnels that bridge local sockets to
 * I2P streams, including HTTP header rewriting, IRC WEBIRC injection,
 * optional TLS, gzip and destination access lists. Server tunnels
 * resolve destinations before connecting and tie each connection to a
 * handler's lifetime.
 *
 */

#include <algorithm>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <utility>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <cstring>
#include <boost/algorithm/string.hpp>
#include "Base.h"
#include "Log.h"
#include "Destination.h"
#include "ClientContext.h"
#include "Crypto.h"
#include "I2PTunnel.h"
#include "PrivateLeaf.h"
#include "LocalClientTLS.h"
#include "HTTPProxy.h"
#include "util.h"

namespace i2p
{
namespace client
{

	namespace
	{
		constexpr size_t MAX_IRC_TAG_BYTES = 256;
		constexpr size_t MAX_IRC_LINE_LENGTH = 510;

		struct IRCLineParts
		{
			std::string_view tags, prefix, verb, rest;
		};

		bool IrcVerbEquals (std::string_view verb, std::string_view upper)
		{
			if (verb.size () != upper.size ()) return false;
			for (size_t i = 0; i < verb.size (); ++i)
			{
				unsigned char ch = static_cast<unsigned char> (verb[i]);
				if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char> (ch - ('a' - 'A'));
				if (ch != static_cast<unsigned char> (upper[i])) return false;
			}
			return true;
		}

		bool IsAllIrcDigits (std::string_view text)
		{
			if (text.empty ()) return false;
			for (unsigned char ch : text)
				if (ch < '0' || ch > '9') return false;
			return true;
		}

		std::string_view NextIrcToken (std::string_view & rest)
		{
			while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
			if (rest.empty ()) return { };
			const auto space = rest.find (' ');
			const auto token = rest.substr (0, space == rest.npos ? rest.size () : space);
			if (space == rest.npos)
				rest = { };
			else
				rest.remove_prefix (space);
			return token;
		}

		bool ParseIRCLine (std::string_view line, bool outbound, IRCLineParts & parts)
		{
			parts = { };
			if (line.empty ()) return false;
			size_t pos = 0;
			if (line[pos] == '@')
			{
				const auto space = line.find (' ');
				if (space == line.npos || space <= 1) return false;
				const auto tagset = line.substr (1, space - 1);
				if (tagset.size () > MAX_IRC_TAG_BYTES) return false;
				for (unsigned char ch : tagset)
					if (ch <= 0x20 || ch == 0x7f) return false;
				size_t start = 0;
				while (start < tagset.size ())
				{
					const auto semi = tagset.find (';', start);
					const auto end = semi == tagset.npos ? tagset.size () : semi;
					if (end == start) return false;
					const auto pair = tagset.substr (start, end - start);
					const auto eq = pair.find ('=');
					const auto key = pair.substr (0, eq);
					if (key.empty ()) return false;
					for (unsigned char ch : key)
					{
						const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
							|| (ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.';
						if (!allowed) return false;
					}
					start = end + 1;
				}
				parts.tags = line.substr (0, space);
				pos = space + 1;
				if (pos >= line.size () || line[pos] == ' ') return false;
			}
			if (line[pos] == ':')
			{
				if (outbound) return false;
				const auto space = line.find (' ', pos);
				if (space == line.npos || space <= pos + 1) return false;
				parts.prefix = line.substr (pos, space - pos);
				pos = space + 1;
				if (pos >= line.size () || line[pos] == ' ') return false;
			}
			if (pos >= line.size () || line[pos] == ' ') return false;
			const auto space = line.find (' ', pos);
			const auto verb = line.substr (pos, space == line.npos ? line.size () - pos : space - pos);
			if (verb.empty () || verb.size () > 32) return false;
			for (unsigned char ch : verb)
			{
				const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
				if (!allowed) return false;
			}
			parts.verb = verb;
			parts.rest = space == line.npos ? std::string_view { } : line.substr (space + 1);
			return true;
		}

		bool IsAllowedInboundCommand (std::string_view verb)
		{
			static constexpr std::string_view allowed[] = { "PING", "MODE", "JOIN", "NICK", "QUIT", "PART", "WALLOPS",
				"ERROR", "KICK", "H", "TOPIC", "AUTHENTICATE", "CAP", "PROTOCTL", "AWAY", "ACCOUNT", "CHGHOST" };
			for (auto name : allowed)
				if (IrcVerbEquals (verb, name)) return true;
			return false;
		}

		bool IsAllowedOutboundCommand (std::string_view verb)
		{
			static constexpr std::string_view allowed[] = { "ACCEPT", "ADMIN", "AUTHENTICATE", "AWAY", "CAP",
				"COMMANDS", "CYCLE", "DCCALLOW", "DEVOICE", "FPART", "HELPME", "HELPOP", "INVITE", "ISON", "JOIN",
				"KICK", "KNOCK", "LINKS", "LIST", "LUSERS", "MAP", "MODE", "MOTD", "NAMES", "NICK", "OPER", "PASS",
				"PONG", "PROTOCTL", "RULES", "SETNAME", "SILENCE", "SSLINFO", "STATS", "TBAN", "TITLE", "TOPIC",
				"UNINVITE", "USERHOST", "USERS", "VHOST", "WATCH", "WHO", "WHOIS", "WHOWAS", "BOTSERV", "BS",
				"CHANSERV", "CS", "HELPSERV", "HOSTSERV", "HS", "MEMOSERV", "MS", "NICKSERV", "NS", "OPERSERV", "OS",
				"STATSERV", "ADCHAT", "ADDMOTD", "ADDOMOTD", "CBAN", "CHATOPS", "CHECK", "CHGHOST", "CHGIDENT",
				"CHGNAME", "CLOSE", "DCCDENY", "DIE", "ELINE", "FILTER", "GLINE", "GLOBOPS", "GZLINE", "HTM",
				"JUMPSERVER", "KILL", "KLINE", "LOADMODULE", "LOCKSERV", "LOCOPS", "MKPASSWD", "NACHAT", "NICKLOCK",
				"NICKUNLOCK", "OLINE", "OPERMOTD", "REHASH", "RELOADMODULE", "RESTART", "RLINE", "SAJOIN", "SAKICK",
				"SAMODE", "SANICK", "SAPART", "SATOPIC", "SDESC", "SETHOST", "SETIDENT", "SHUN", "SPAMFILTER", "SQUIT",
				"TEMPSHUN", "TLINE", "UNDCCDENY", "UNLOCKSERV", "WALLOPS", "ZLINE" };
			for (auto name : allowed)
				if (IrcVerbEquals (verb, name)) return true;
			return false;
		}

		bool MessageStartsDcc (std::string_view message)
		{
			while (!message.empty () && (message.front () == ' ' || message.front () == ':')) message.remove_prefix (1);
			auto starts = [message] (std::string_view prefix)
			{
				return message.size () >= prefix.size () && boost::iequals (message.substr (0, prefix.size ()), prefix);
			};
			return starts ("DCC ") || starts ("XDCC ");
		}

		// Host header values must be one bounded token without CR, LF,
		// tabs, controls or interior spaces. Leading/trailing spaces are
		// trimmed like Java's config handling; line breaks are rejected
		// rather than silently stripped.
		bool NormalizeHostHeaderValue (std::string_view input, std::string & output)
		{
			while (!input.empty () && (input.front () == ' ' || input.front () == '\t')) input.remove_prefix (1);
			while (!input.empty () && (input.back () == ' ' || input.back () == '\t')) input.remove_suffix (1);
			if (input.size () > FilterDefinition::MAX_TARGET_LENGTH) return false;
			for (const unsigned char ch : input)
				if (ch <= 0x20 || ch == 0x7f) return false;
			output.assign (input);
			return true;
		}

		// CTCP is restricted to ACTION; DCC/XDCC and other CTCP are
		// always dropped because no local DCC helper is enabled.
		bool FilterIrcChat (std::string_view line, const IRCLineParts & parts, std::string & output)
		{
			auto rest = parts.rest;
			const auto target = NextIrcToken (rest);
			if (target.empty ()) return false;
			while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
			if (rest.empty ()) return false;
			const bool hasCtcp = line.find ('\x01') != line.npos;
			if (!hasCtcp)
			{
				if (MessageStartsDcc (rest)) return false;
				output.append (line).append ("\r\n");
				return true;
			}
			size_t markers = 0, first = line.npos, last = line.npos;
			for (size_t i = 0; i < line.size (); ++i)
				if (line[i] == '\x01')
				{
					if (markers == 0) first = i;
					last = i;
					++markers;
				}
			if (markers != 2 || first == line.npos || last <= first) return false;
			const auto ctcp = line.substr (first + 1, last - first - 1);
			if (ctcp.starts_with ("ACTION ") || ctcp == "ACTION")
			{
				output.append (line).append ("\r\n");
				return true;
			}
			return false; // DCC, XDCC and all other CTCP
		}
	} // namespace

	IRCClientFilter::IRCClientFilter (bool outbound, std::shared_ptr<std::string> expectedPong)
		: m_Outbound (outbound)
		, m_ExpectedPong (expectedPong ? std::move (expectedPong) : std::make_shared<std::string> ())
	{
	}

	IRCClientFilter::~IRCClientFilter ()
	{
		if (!m_Line.empty ()) OPENSSL_cleanse (m_Line.data (), m_Line.size ());
	}

	bool IRCClientFilter::Expired (Clock::time_point now) const
	{
		return !m_Line.empty () && now - m_Started >= std::chrono::seconds (30);
	}

	void IRCClientFilter::FilterLine (std::string_view line, std::string & output)
	{
		bool hasCtcp = false;
		for (unsigned char ch : line)
		{
			if (ch == 0x01)
			{
				hasCtcp = true;
				continue;
			}
			if (ch < 0x20 || ch == 0x7f) return;
		}
		IRCLineParts parts;
		if (!ParseIRCLine (line, m_Outbound, parts)) return;
		if (hasCtcp && !(IrcVerbEquals (parts.verb, "PRIVMSG") || IrcVerbEquals (parts.verb, "NOTICE"))) return;
		if (!m_Outbound)
		{
			if (IsAllIrcDigits (parts.verb))
			{
				output.append (line).append ("\r\n");
				return;
			}
			if (IrcVerbEquals (parts.verb, "PONG"))
			{
				if (m_ExpectedPong && !m_ExpectedPong->empty ())
				{
					output.append (*m_ExpectedPong).append ("\r\n");
					m_ExpectedPong->clear ();
				}
				else
					output.append (line).append ("\r\n");
				return;
			}
			if (IrcVerbEquals (parts.verb, "PRIVMSG") || IrcVerbEquals (parts.verb, "NOTICE"))
			{
				FilterIrcChat (line, parts, output);
				return;
			}
			if (IsAllowedInboundCommand (parts.verb)) output.append (line).append ("\r\n");
			return;
		}
		if (IrcVerbEquals (parts.verb, "PING"))
		{
			m_ExpectedPong->clear ();
			auto rest = parts.rest;
			const auto first = NextIrcToken (rest);
			if (first.empty ())
			{
				output.append ("PING\r\n");
				return;
			}
			const auto second = NextIrcToken (rest);
			const auto extra = NextIrcToken (rest);
			if (second.empty ())
			{
				output.append ("PING ").append (first).append ("\r\n");
				return;
			}
			if (!extra.empty ()) return;
			output.append ("PING ").append (first).append ("\r\n");
			m_ExpectedPong->assign ("PONG ").append (second).append (" :").append (first);
			return;
		}
		if (IrcVerbEquals (parts.verb, "USER"))
		{
			auto rest = parts.rest;
			const auto username = NextIrcToken (rest);
			const auto second = NextIrcToken (rest);
			while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
			if (username.empty () || second.empty () || rest.empty ()) return;
			// Match Java IRCFilter: preserve numeric RFC 2812 mode,
			// normalize the server/unused field and retain only the
			// realname after the final colon.
			const auto servername = rest.starts_with ("* ") ? std::string_view ("*")
				: std::string_view ("localhost");
			const auto colon = rest.rfind (':');
			const auto realname = colon == rest.npos ? std::string_view ("realname") : rest.substr (colon + 1);
			output.append ("USER ").append (username).push_back (' ');
			if (IsAllIrcDigits (second))
				output.append (second);
			else
				output.append ("hostname");
			output.push_back (' ');
			output.append (servername).append (" :").append (realname).append ("\r\n");
			return;
		}
		if (IrcVerbEquals (parts.verb, "PART"))
		{
			auto rest = parts.rest;
			const auto channel = NextIrcToken (rest);
			if (channel.empty ()) return;
			output.append ("PART ").append (channel).append (" :leaving\r\n");
			return;
		}
		if (IrcVerbEquals (parts.verb, "QUIT"))
		{
			output.append ("QUIT :leaving\r\n");
			return;
		}
		if (IrcVerbEquals (parts.verb, "PRIVMSG") || IrcVerbEquals (parts.verb, "NOTICE"))
		{
			FilterIrcChat (line, parts, output);
			return;
		}
		if (IsAllowedOutboundCommand (parts.verb)) output.append (line).append ("\r\n");
	}

	bool IRCClientFilter::Feed (std::string_view input, std::string & output, Clock::time_point now)
	{
		output.clear ();
		auto fail = [this] ()
		{
			if (!m_Line.empty ())
			{
				OPENSSL_cleanse (m_Line.data (), m_Line.size ());
				m_Line.clear ();
			}
			return false;
		};
		if (Expired (now) || input.size () > I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE) return fail ();
		if (!m_Count || now - m_Window >= std::chrono::minutes (1))
		{
			m_Window = now;
			m_Count = 0;
		}
		if (m_Line.capacity () < 512) m_Line.reserve (512);
		for (char ch : input)
		{
			if (m_Line.empty ()) m_Started = now;
			if (ch == '\n')
			{
				if (++m_Count > (m_Outbound ? 240u : 4096u)) return fail ();
				auto line = std::string_view (m_Line);
				if (line.ends_with ('\r')) line.remove_suffix (1);
				if (line.size () > MAX_IRC_LINE_LENGTH) return fail ();
				FilterLine (line, output);
				if (!m_Line.empty ()) OPENSSL_cleanse (m_Line.data (), m_Line.size ());
				m_Line.clear ();
			}
			else
			{
				if (m_Line.size () >= MAX_IRC_LINE_LENGTH + 1 || m_Line.ends_with ('\r') || ch == '\0') return fail ();
				m_Line.push_back (ch);
			}
		}
		return true;
	}

	IRCServerOptions & IRCServerOptions::operator= (const IRCServerOptions & other)
	{
		if (this == &other) return *this;
		if (!cloakKey.empty ()) OPENSSL_cleanse (cloakKey.data (), cloakKey.size ());
		if (!webircPassword.empty ()) OPENSSL_cleanse (webircPassword.data (), webircPassword.size ());
		method = other.method;
		cloakKey = other.cloakKey;
		fakeHostname = other.fakeHostname;
		webircPassword = other.webircPassword;
		webircSpoofIP = other.webircSpoofIP;
		return *this;
	}

	IRCServerOptions::~IRCServerOptions ()
	{
		if (!cloakKey.empty ()) OPENSSL_cleanse (cloakKey.data (), cloakKey.size ());
		if (!webircPassword.empty ()) OPENSSL_cleanse (webircPassword.data (), webircPassword.size ());
	}

	namespace
	{
		std::string_view TrimIRCOption (std::string_view value)
		{
			while (!value.empty ()
				&& (value.front () == ' ' || value.front () == '\t' || value.front () == '\r'
					|| value.front () == '\n'))
				value.remove_prefix (1);
			while (!value.empty ()
				&& (value.back () == ' ' || value.back () == '\t' || value.back () == '\r' || value.back () == '\n'))
				value.remove_suffix (1);
			return value;
		}

		bool ValidateIRCHostname (std::string_view value)
		{
			if (value.empty () || value.size () > 255) return false;
			for (size_t i = 0; i < value.size (); ++i)
			{
				const unsigned char ch = static_cast<unsigned char> (value[i]);
				if (ch == '%')
				{
					if (++i >= value.size () || (value[i] != 'f' && value[i] != 'c')) return false;
					continue;
				}
				const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
					|| ch == '.' || ch == '-' || ch == '_';
				if (!allowed) return false;
			}
			return true;
		}

		bool ValidateIRCToken (std::string_view value, size_t maxLength)
		{
			if (value.empty () || value.size () > maxLength) return false;
			for (unsigned char ch : value)
				if (ch <= 0x20 || ch == 0x7f) return false;
			return true;
		}
	} // namespace

	bool ParseIRCServerMethod (std::string_view text, IRCServerMethod & method)
	{
		const auto value = TrimIRCOption (text);
		if (boost::iequals (value, "user"))
		{
			method = IRCServerMethod::eUser;
			return true;
		}
		if (boost::iequals (value, "webirc"))
		{
			method = IRCServerMethod::eWebirc;
			return true;
		}
		return false;
	}

	bool ValidateIRCServerOptions (const IRCServerOptions & options, std::string & error)
	{
		error.clear ();
		if (options.method != IRCServerMethod::eUser && options.method != IRCServerMethod::eWebirc)
		{
			error = "invalid IRC server method";
			return false;
		}
		if (!ValidateIRCHostname (options.fakeHostname))
		{
			error = "invalid IRC fakeHostname";
			return false;
		}
		if (!ValidateIRCToken (options.webircSpoofIP, 64))
		{
			error = "invalid IRC webircSpoofIP";
			return false;
		}
		boost::system::error_code addressError;
		boost::asio::ip::make_address (options.webircSpoofIP, addressError);
		if (addressError)
		{
			error = "invalid IRC webircSpoofIP address";
			return false;
		}
		if (!options.webircPassword.empty () && !ValidateIRCToken (options.webircPassword, 256))
		{
			error = "invalid IRC webircPassword";
			return false;
		}
		if (options.method == IRCServerMethod::eWebirc && options.webircPassword.empty ())
		{
			error = "IRC webirc method requires webircPassword";
			return false;
		}
		const auto cloak = TrimIRCOption (options.cloakKey);
		if (options.cloakKey.size () > 256 || cloak.find ('\0') != cloak.npos || cloak.find ('\r') != cloak.npos
			|| cloak.find ('\n') != cloak.npos)
		{
			error = "invalid IRC cloakKey";
			return false;
		}
		return true;
	}

	std::array<uint8_t, 32> DeriveIRCServerCloakKey (std::string_view passphrase)
	{
		const auto trimmed = TrimIRCOption (passphrase);
		std::array<uint8_t, 32> key { };
		unsigned int length = 0;
		if (EVP_Digest (trimmed.data (), trimmed.size (), key.data (), &length, EVP_sha256 (), nullptr) != 1
			|| length != key.size ())
			throw std::runtime_error ("Unable to derive IRC cloak key");
		return key;
	}

	std::string FormatIRCServerCloakHost (
		const i2p::data::IdentityEx & identity, const std::array<uint8_t, 32> & cloakKey, std::string_view fakeHostname)
	{
		const size_t identityLength = identity.GetFullLen ();
		if (!identityLength || identityLength > 4096) return { };
		std::vector<uint8_t> input (identityLength + cloakKey.size ());
		if (identity.ToBuffer (input.data (), identityLength) != identityLength) return { };
		std::memcpy (input.data () + identityLength, cloakKey.data (), cloakKey.size ());
		std::array<uint8_t, 32> digest { };
		unsigned int digestLength = 0;
		if (EVP_Digest (input.data (), input.size (), digest.data (), &digestLength, EVP_sha256 (), nullptr) != 1
			|| digestLength != digest.size ())
			return { };
		const auto full = identity.GetIdentHash ().ToBase32 ();
		const auto cloaked = i2p::data::ByteStreamToBase32 (digest.data (), digest.size ());
		std::string result (fakeHostname);
		auto replaceAll = [&result] (std::string_view token, std::string_view value)
		{
			size_t pos = 0;
			while ((pos = result.find (token, pos)) != std::string::npos)
			{
				result.replace (pos, token.size (), value);
				pos += value.size ();
			}
		};
		replaceAll ("%f", full);
		replaceAll ("%c", cloaked);
		return result;
	}

	std::string FormatIRCServerWebIrcCommand (const IRCServerOptions & options, std::string_view cloakedHostname)
	{
		if (options.method != IRCServerMethod::eWebirc || options.webircPassword.empty () || cloakedHostname.empty ()
			|| !ValidateIRCToken (options.webircPassword, 256) || !ValidateIRCToken (options.webircSpoofIP, 64))
			return { };
		std::string command = "WEBIRC ";
		command.append (options.webircPassword).append (" cgiirc ").append (cloakedHostname).push_back (' ');
		command.append (options.webircSpoofIP).append ("\r\n");
		return command;
	}

	IRCServerRegistrationParser::IRCServerRegistrationParser (std::string cloakedHostname, Clock::time_point started)
		: m_Hostname (std::move (cloakedHostname))
		, m_Started (started)
	{
	}

	IRCServerRegistrationParser::~IRCServerRegistrationParser ()
	{
		Clear ();
		if (!m_Hostname.empty ()) OPENSSL_cleanse (m_Hostname.data (), m_Hostname.size ());
	}

	void IRCServerRegistrationParser::Clear ()
	{
		if (!m_Line.empty ()) OPENSSL_cleanse (m_Line.data (), m_Line.size ());
		if (!m_Pending.empty ()) OPENSSL_cleanse (m_Pending.data (), m_Pending.size ());
		m_Line.clear ();
		m_Pending.clear ();
	}

	bool IRCServerRegistrationParser::Expired (Clock::time_point now) const
	{
		return now >= m_Started + std::chrono::seconds (TIMEOUT_SECONDS);
	}

	IRCServerRegistrationParser::Result IRCServerRegistrationParser::Feed (
		std::string_view input, std::string & output, Clock::time_point now)
	{
		output.clear ();
		if (m_Failed) return Result::eRegistrationError;
		if (m_Complete)
		{
			output.assign (input);
			return Result::eComplete;
		}
		if (Expired (now))
		{
			m_Failed = true;
			Clear ();
			return Result::eTimeout;
		}
		for (size_t i = 0; i < input.size (); ++i)
		{
			const char ch = input[i];
			if (ch == '\n')
			{
				if (m_Lines >= MAX_LINES)
				{
					m_Failed = true;
					Clear ();
					return Result::eRegistrationError;
				}
				++m_Lines;
				std::string_view line (m_Line);
				if (line.ends_with ('\r')) line.remove_suffix (1);
				auto badProtocol = [] (std::string_view value)
				{
					static constexpr std::string_view bad[]
						= { "GET ", "HEAD ", "POST ", "GNUTELLA CONNECT", "\023BitTorrent protocol" };
					for (auto prefix : bad)
						if (value.starts_with (prefix)) return true;
					return false;
				};
				if (m_Lines == 1 && badProtocol (line))
				{
					m_Failed = true;
					Clear ();
					return Result::eRegistrationError;
				}
				auto trim = [] (std::string_view value)
				{
					while (!value.empty () && (value.front () == ' ' || value.front () == '\t'))
						value.remove_prefix (1);
					while (!value.empty () && (value.back () == ' ' || value.back () == '\t')) value.remove_suffix (1);
					return value;
				};
				const auto trimmed = trim (line);
				if (trimmed.empty () || (m_Lines == 1 && badProtocol (trimmed)))
				{
					m_Failed = true;
					Clear ();
					return Result::eRegistrationError;
				}
				std::array<std::string_view, 5> fields { };
				size_t count = 0, pos = 0;
				while (pos < trimmed.size () && count < fields.size ())
				{
					while (pos < trimmed.size () && trimmed[pos] == ' ') ++pos;
					if (pos >= trimmed.size ()) break;
					if (count + 1 == fields.size ())
					{
						fields[count++] = trimmed.substr (pos);
						break;
					}
					const auto end = trimmed.find (' ', pos);
					if (end == std::string_view::npos)
					{
						fields[count++] = trimmed.substr (pos);
						break;
					}
					fields[count++] = trimmed.substr (pos, end - pos);
					pos = end;
				}
				size_t idx = 0;
				if (count && fields[0].front () == ':') ++idx;
				if (idx >= count)
				{
					m_Failed = true;
					Clear ();
					return Result::eRegistrationError;
				}
				const auto command = fields[idx++];
				if (IrcVerbEquals (command, "USER"))
				{
					if (count < idx + 4)
					{
						m_Failed = true;
						Clear ();
						return Result::eRegistrationError;
					}
					m_Pending.append ("USER ");
					m_Pending.append (fields[idx]);
					m_Pending.push_back (' ');
					m_Pending.append (m_Hostname);
					m_Pending.push_back (' ');
					m_Pending.append (fields[idx + 2]);
					m_Pending.push_back (' ');
					m_Pending.append (fields[idx + 3]);
					m_Pending.append ("\r\n");
				}
				else
				{
					m_Pending.append (trimmed);
					m_Pending.append ("\r\n");
				}
				if (m_Pending.size () > MAX_REGISTRATION_BYTES)
				{
					m_Failed = true;
					Clear ();
					return Result::eRegistrationError;
				}
				const bool complete = IrcVerbEquals (command, "USER") || IrcVerbEquals (command, "SERVER");
				if (!m_Line.empty ()) OPENSSL_cleanse (m_Line.data (), m_Line.size ());
				m_Line.clear ();
				if (complete)
				{
					m_Complete = true;
					output.swap (m_Pending);
					if (!m_Pending.empty ()) OPENSSL_cleanse (m_Pending.data (), m_Pending.size ());
					m_Pending.clear ();
					if (i + 1 < input.size ()) output.append (input.substr (i + 1));
					return Result::eComplete;
				}
				continue;
			}
			if (ch == '\0' || (static_cast<unsigned char> (ch) < 0x20 && ch != '\r'))
			{
				m_Failed = true;
				Clear ();
				return Result::eRegistrationError;
			}
			if (m_Line.size () >= MAX_LINE_LENGTH - 1)
			{
				m_Failed = true;
				Clear ();
				return Result::eRegistrationError;
			}
			m_Line.push_back (ch);
		}
		return Result::ePending;
	}

	void I2PTunnelConnection::CheckIRCDeadline ()
	{
		auto admission = ListenerGuard ();
		if (m_Closed || !m_IRC) return;
		const auto now = IRCClientFilter::Clock::now ();
		if (m_IRC->incoming.Expired (now) || m_IRC->outgoing.Expired (now) || now >= m_IRC->expires
			|| (!m_IRC->pendingWrite.empty () && now - m_IRC->writeStarted >= std::chrono::seconds (30)))
		{
			Terminate ();
			return;
		}
		m_IRC->timer.expires_after (std::chrono::seconds (1));
		m_IRC->timer.async_wait (
			[weak = weak_from_this ()] (const boost::system::error_code & ec)
			{
				if (!ec)
					if (auto self = weak.lock ()) self->CheckIRCDeadline ();
			});
	}

	/* set standard socket options */
	static void I2PTunnelSetSocketOptions (std::shared_ptr<boost::asio::ip::tcp::socket> socket)
	{
		if (socket && socket->is_open ())
		{
			boost::asio::socket_base::receive_buffer_size option (I2P_TUNNEL_CONNECTION_BUFFER_SIZE);
			socket->set_option (option);
		}
	}

	std::shared_ptr<TunnelListenerTLS> TunnelListenerTLS::Load ()
	{
		return ReadPrivateLeaf ("tunnel.crt", 65536,
			[] (std::string_view chain)
			{
				return ReadPrivateLeaf ("tunnel.key", 16384,
					[chain] (std::string_view key) { return std::make_shared<TunnelListenerTLS> (chain, key); });
			});
	}

	TunnelListenerTLS::TunnelListenerTLS (std::string_view chain, std::string_view key)
	{
		LocalClientTLS::Configure (m_Context, chain, key);
		unsigned int size = 0;
		if (EVP_Digest (chain.data (), chain.size (), m_ChainStamp.data (), &size, EVP_sha256 (), nullptr) != 1
			|| size != m_ChainStamp.size ())
			throw std::runtime_error ("Failed to identify listener chain");
	}

	bool TunnelListenerTLS::ValidNow () const
	{
		auto * leaf = SSL_CTX_get0_certificate (m_Context.native_handle ());
		return leaf && i2p::crypto::X509TimeWindow (X509_get0_notBefore (leaf), X509_get0_notAfter (leaf));
	}

	i2p::data::TrustEntry TunnelListenerTLS::Certificate () const
	{
		auto * leaf = SSL_CTX_get0_certificate (m_Context.native_handle ());
		std::unique_ptr<X509, decltype (&X509_free)> snapshot (leaf ? X509_dup (leaf) : nullptr, X509_free);
		return i2p::data::TrustEntry::Observe (snapshot.get ());
	}

	// Serialize the native socket initiations inside each Asio
	// composed TLS operation with administrative close. Neither
	// cancellation nor a stale handler check alone protects them.
	class TunnelTLSWire
	{
		using Socket = boost::asio::ip::tcp::socket;
		class Transport
		{
		public:
			using lowest_layer_type = Transport;
			using executor_type = Socket::executor_type;
			explicit Transport (std::shared_ptr<Socket> socket)
				: m_Socket (std::move (socket))
				, m_Executor (m_Socket->get_executor ())
			{
			}
			Transport & lowest_layer () { return *this; }
			const Transport & lowest_layer () const { return *this; }
			executor_type get_executor () const noexcept { return m_Executor; }
			template <typename Buffers, typename Handler>
			void async_read_some (const Buffers & buffers, Handler && handler)
			{
				std::lock_guard lock (m_Mutex);
				m_Socket->async_read_some (buffers, std::forward<Handler> (handler));
			}
			template <typename Buffers, typename Handler>
			void async_write_some (const Buffers & buffers, Handler && handler)
			{
				std::lock_guard lock (m_Mutex);
				m_Socket->async_write_some (buffers, std::forward<Handler> (handler));
			}
			void Close ()
			{
				std::lock_guard lock (m_Mutex);
				boost::system::error_code ignored;
				m_Socket->close (ignored);
			}

		private:
			std::shared_ptr<Socket> m_Socket;
			executor_type m_Executor;
			std::mutex m_Mutex;
		};

	public:
		TunnelTLSWire (std::shared_ptr<TunnelListenerTLS> identity, const std::shared_ptr<Socket> & socket)
			: listener (std::move (identity))
			, stream (socket, listener->m_Context)
		{
		}
		// Owner callbacks can synchronously re-enter Terminate.
		// Gate precedes the inner socket lock. SSL operations
		// themselves run only on the destination executor.
		std::shared_ptr<TunnelListenerTLS> listener;
		std::recursive_mutex gate;
		boost::asio::ssl::stream<Transport> stream;
		std::shared_ptr<boost::asio::steady_timer> deadline;
		void Close ()
		{
			deadline.reset ();
			stream.next_layer ().Close ();
		}
	};

	std::unique_lock<std::recursive_mutex> I2PTunnelConnection::ListenerGuard () const
	{
		if (m_Listener) return std::unique_lock (m_Listener->gate);
		return std::unique_lock (m_SocketGate);
	}

	I2PTunnelConnection::I2PTunnelConnection (std::shared_ptr<I2PService> owner,
		std::shared_ptr<boost::asio::ip::tcp::socket> socket, std::shared_ptr<const i2p::data::LeaseSet> leaseSet,
		uint16_t port)
		: I2PServiceHandler (owner)
		, m_Socket (socket)
		, m_IsReceiving (false)
	{
		auto service = GetOwner ();
		if (service) m_Stream = service->GetLocalDestination ()->CreateStream (leaseSet, port);
	}

	I2PTunnelConnection::I2PTunnelConnection (std::shared_ptr<I2PService> owner,
		std::shared_ptr<boost::asio::ip::tcp::socket> socket, std::shared_ptr<i2p::stream::Stream> stream,
		bool filterIRC, std::shared_ptr<TunnelTLSWire> listener)
		: I2PServiceHandler (owner)
		, m_IRC (filterIRC ? std::make_unique<IRCSession> (owner->GetService ()) : nullptr)
		, m_Socket (socket)
		, m_Listener (std::move (listener))
		, m_Stream (stream)
		, m_IsReceiving (false)
	{
	}

	I2PTunnelConnection::I2PTunnelConnection (std::shared_ptr<I2PService> owner,
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target,
		std::shared_ptr<boost::asio::ssl::context> sslCtx)
		: I2PServiceHandler (owner)
		, m_Stream (stream)
		, m_RemoteEndpoint (target)
		, m_IsReceiving (false)
	{
		m_Socket = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
		if (sslCtx)
		{
			m_SSL = std::make_shared<boost::asio::ssl::stream<boost::asio::ip::tcp::socket &>> (*m_Socket, *sslCtx);
			const auto * server = dynamic_cast<const I2PServerTunnel *> (owner.get ());
			m_BackendTLS = server ? server->BackendTLS () : nullptr;
			if (!server || !m_BackendTLS || !stream
				|| !server->ConfigureBackendTLS (m_SSL->native_handle (), stream->GetLocalPort ()))
			{
				if (m_BackendTLS) m_BackendTLS->Record (BackendTLSObservation::Result::Setup);
				throw std::runtime_error ("Unable to bind tunnel TLS peer identity");
			}
		}
	}

	I2PTunnelConnection::~I2PTunnelConnection ()
	{
		if (m_IRC && !m_IRC->pendingWrite.empty ())
			OPENSSL_cleanse (m_IRC->pendingWrite.data (), m_IRC->pendingWrite.size ());
	}

	void I2PTunnelConnection::I2PConnect (const uint8_t * msg, size_t len)
	{
		auto admission = ListenerGuard ();
		if (!m_Closed && m_Stream && m_Socket && m_Socket->is_open ())
		{
			std::string filtered;
			if (m_IRC)
			{
				CheckIRCDeadline ();
				if (m_Closed) return;
				if (msg
					&& !m_IRC->outgoing.Feed (
						{ reinterpret_cast<const char *> (msg), len }, filtered, IRCClientFilter::Clock::now ()))
					return Terminate ();
				msg = filtered.empty () ? nullptr : reinterpret_cast<const uint8_t *> (filtered.data ());
				len = filtered.size ();
			}
			if (msg && len)
			{
				// Preprocessed proxy data may be larger than the normal
				// read window. Charge it until the stream consumes it.
				I2PTunnelConnection::WriteToStream (msg, len);
			}
			else
			{
				// An empty send starts the SYN without waiting for local data.
				// Receive() forwards that data through the bounded async path.
				m_Stream->Send (nullptr, 0);
			}
			StreamReceive ();
			Receive ();
		}
		else
			Terminate ();
	}

	boost::asio::ip::address GetLoopbackAddressFor (const i2p::data::IdentHash & addr)
	{
		boost::asio::ip::address_v4::bytes_type bytes;
		const uint8_t * ident = addr;
		bytes[0] = 127;
		memcpy (bytes.data () + 1, ident, 3);
		boost::asio::ip::address ourIP = boost::asio::ip::address_v4 (bytes);
		return ourIP;
	}

	boost::asio::ip::address GetLoopbackAddress6For (const i2p::data::IdentHash & addr)
	{
		boost::asio::ip::address_v6::bytes_type bytes;
		const uint8_t * ident = addr;
		bytes[0] = 0xfd;
		memcpy (bytes.data () + 1, ident, 15);
		boost::asio::ip::address ourIP = boost::asio::ip::address_v6 (bytes);
		return ourIP;
	}

#ifdef __linux__
	static void MapToLoopback (
		std::shared_ptr<boost::asio::ip::tcp::socket> sock, const i2p::data::IdentHash & addr, bool isV4)
	{
		if (sock)
		{
			// bind to 127.x.x.x address for ipv4 where x.x.x are first three
			// bytes from ident bind to fdxx.xxxx.xxxx.xxxx.xxxx.xxxx.xxxx.xxxx
			// address for ipv6 where xx.xxxx.xxxx.xxxx.xxxx.xxxx.xxxx.xxxx are
			// first 15 bytes from ident
			auto ourIP = isV4 ? GetLoopbackAddressFor (addr) : GetLoopbackAddress6For (addr);
			boost::system::error_code ec;
			sock->bind (boost::asio::ip::tcp::endpoint (ourIP, 0), ec);
			if (ec)
				LogPrint (eLogError, "I2PTunnel: Can't bind ourIP to ", i2p::util::net::FormatAddress (ourIP), ": ",
					ec.message ());
		}
	}
#endif

	void I2PTunnelConnection::Connect (bool isUniqueLocal)
	{
		auto admission = ListenerGuard ();
		if (m_Closed) return;
#ifndef __linux__
		(void)isUniqueLocal; // unique-local loopback mapping is Linux-only
#endif
		if (m_Socket)
		{
			I2PTunnelSetSocketOptions (m_Socket);
			boost::system::error_code openError;
#ifdef __linux__
			if (isUniqueLocal && m_RemoteEndpoint.address ().is_loopback ())
			{
				auto identity = m_Stream ? m_Stream->GetRemoteIdentity () : nullptr;
				if (!identity)
				{
					Terminate ();
					return;
				}
				auto ident = identity->GetIdentHash ();
				if (m_RemoteEndpoint.address ().is_v4 ())
				{
					m_Socket->open (boost::asio::ip::tcp::v4 (), openError);
					if (!openError) MapToLoopback (m_Socket, ident, true);
				}
				else if (m_RemoteEndpoint.address ().is_v6 ())
				{
					m_Socket->open (boost::asio::ip::tcp::v6 (), openError);
					if (!openError) MapToLoopback (m_Socket, ident, false);
				}
			}
#endif
			if (openError)
			{
				LogPrint (eLogError, "I2PTunnel: Can't open backend socket: ", openError.message ());
				Terminate ();
				return;
			}
			try
			{
				m_Socket->async_connect (m_RemoteEndpoint,
					std::bind (&I2PTunnelConnection::HandleConnect, shared_from_this (), std::placeholders::_1));
			}
			catch (const std::exception & ex)
			{
				LogPrint (eLogError, "I2PTunnel: Connect initiation failed: ", ex.what ());
				Terminate ();
			}
		}
	}

	void I2PTunnelConnection::Connect (const boost::asio::ip::address & localAddress)
	{
		auto admission = ListenerGuard ();
		if (m_Closed) return;
		if (m_Socket)
		{
			boost::system::error_code ec;
			if (m_RemoteEndpoint.address ().is_v6 ())
				m_Socket->open (boost::asio::ip::tcp::v6 (), ec);
			else
				m_Socket->open (boost::asio::ip::tcp::v4 (), ec);
			if (ec)
			{
				LogPrint (eLogError, "I2PTunnel: Can't open backend socket: ", ec.message ());
				Terminate ();
				return;
			}
			m_Socket->bind (boost::asio::ip::tcp::endpoint (localAddress, 0), ec);
			if (ec)
				LogPrint (eLogError, "I2PTunnel: Can't bind to ", i2p::util::net::FormatAddress (localAddress), ": ",
					ec.message ());
		}
		Connect (false);
	}

	void I2PTunnelConnection::Terminate ()
	{
		auto admission = ListenerGuard ();
		if (Kill ()) return;
		// Keep the TLS stream alive until composed operations drain.
		m_Closed = true;
		m_HandshakePending = false;
		m_SocketWork.reset ();
		if (auto stream = std::move (m_Stream))
		{
			// Keep destination work through close submission. A rejected
			// post cannot prevent socket closure or registry removal.
			try
			{
				if (stream->GetStatus () != i2p::stream::eStreamStatusTerminated)
				{
					if (m_SubmissionCheckpointForTesting) m_SubmissionCheckpointForTesting ();
					stream->AsyncClose ();
				}
			}
			catch (...)
			{
				LogPrint (eLogError, "I2PTunnel: Unable to submit stream close");
			}
			m_StreamWork.reset ();
		}
		if (m_Listener)
			m_Listener->Close ();
		else if (m_Socket && m_Socket->is_open ())
		{
			boost::system::error_code ec;
			m_Socket->shutdown (boost::asio::ip::tcp::socket::shutdown_send, ec); // avoid RST
			m_Socket->close (ec);
		}
		Done (shared_from_this ());
	}

	bool I2PTunnelConnection::CanSendStreamData () const
	{
		if (!m_Stream) return false;
		const auto status = m_Stream->GetStatus ();
		return status == i2p::stream::eStreamStatusNew || status == i2p::stream::eStreamStatusOpen;
	}

	void I2PTunnelConnection::KeepTransferExecutorsRunning ()
	{
		if (!m_SocketWork) m_SocketWork.emplace (m_Socket->get_executor ());
		if (!m_StreamWork) m_StreamWork.emplace (m_Stream->GetService ().get_executor ());
	}

	void I2PTunnelConnection::Receive ()
	{
		auto admission = ListenerGuard ();
		if (m_Closed || m_IsReceiving || !CanSendStreamData ()) return;
		if (!m_Socket) return Terminate ();
		// Count every tunnel send from submission through completion.
		// A stream queue snapshot misses pending posts and can still
		// include retired bytes when the executors run concurrently.
		// IRC filtering may expand a chunk, so serialize those sends.
		if (m_IRC && m_PendingSendBytes) return;
		if (m_PendingSendBytes >= I2P_TUNNEL_CONNECTION_STREAM_MAX_SEND_BUFFER_SIZE) return;
		const size_t bufSize = std::min (
			I2P_TUNNEL_CONNECTION_BUFFER_SIZE, I2P_TUNNEL_CONNECTION_STREAM_MAX_SEND_BUFFER_SIZE - m_PendingSendBytes);
		m_IsReceiving = true;
		try
		{
			auto buffer = boost::asio::buffer (m_Buffer, bufSize);
			auto complete = [self = shared_from_this ()] (const boost::system::error_code & ec, size_t count)
			{
				self->HandleReceive (ec, count);
			};
			if (m_Listener)
				m_Listener->stream.async_read_some (buffer, std::move (complete));
			else if (m_SSL)
				m_SSL->async_read_some (buffer, std::move (complete));
			else
				m_Socket->async_read_some (buffer, std::move (complete));
		}
		catch (const std::exception &)
		{
			m_IsReceiving = false;
			Terminate ();
		}
	}

	void I2PTunnelConnection::HandleReceive (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto admission = ListenerGuard ();
		m_IsReceiving = false;
		if (m_Closed || !CanSendStreamData ()) return;
		if (ecode || !bytes_transferred || bytes_transferred > sizeof (m_Buffer))
		{
			if (ecode && ecode != boost::asio::error::operation_aborted && ecode != boost::asio::error::bad_descriptor
				&& ecode != boost::asio::error::eof)
				LogPrint (eLogError, "I2PTunnel: Read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			if (m_IRC)
			{
				std::string filtered;
				if (!m_IRC->outgoing.Feed ({ reinterpret_cast<const char *> (m_Buffer), bytes_transferred }, filtered,
						IRCClientFilter::Clock::now ()))
					return Terminate ();
				if (!filtered.empty ())
					WriteToStream (reinterpret_cast<const uint8_t *> (filtered.data ()), filtered.size ());
			}
			else
				WriteToStream (m_Buffer, bytes_transferred);
			Receive (); // try to receive more while being sent to stream
		}
	}

	void I2PTunnelConnection::WriteToStream (const uint8_t * buf, size_t len)
	{
		auto admission = ListenerGuard ();
		if (m_Closed || !CanSendStreamData () || !len) return;
		constexpr size_t limit = I2P_TUNNEL_CONNECTION_STREAM_MAX_SEND_BUFFER_SIZE;
		if (!buf || !m_Socket || m_PendingSendBytes >= limit
			|| (m_PendingSendBytes && len > limit - m_PendingSendBytes))
			return Terminate ();
		m_PendingSendBytes += len;
		try
		{
			KeepTransferExecutorsRunning ();
			m_Stream->AsyncSend (buf, len,
				[weak = weak_from_this (), len] (
					const boost::system::error_code & error, size_t sent)
				{
					// Resume reads outside send queue retirement. If the
					// submission fails, retire the tunnel immediately.
					auto tunnel = weak.lock ();
					if (!tunnel) return;
					auto lock = tunnel->ListenerGuard ();
					if (tunnel->IsClosed ()) return;
					try
					{
						if (tunnel->m_SubmissionCheckpointForTesting) tunnel->m_SubmissionCheckpointForTesting ();
						boost::asio::post (tunnel->m_Socket->get_executor (),
							[weak, error, sent, len]
							{
								if (auto self = weak.lock ()) self->HandleStreamWrite (error, sent, len);
							});
					}
					catch (...)
					{
						tunnel->Terminate ();
					}
				});
		}
		catch (const std::exception &)
		{
			m_PendingSendBytes -= len;
			return Terminate ();
		}
		if (auto owner = GetOwner ()) owner->UpdateLastActivityTime ();
	}

	void I2PTunnelConnection::HandleStreamWrite (const boost::system::error_code & error, size_t sent, size_t expected)
	{
		auto admission = ListenerGuard ();
		if (m_Closed) return;
		if (expected > m_PendingSendBytes) return Terminate ();
		m_PendingSendBytes -= expected;
		if (!m_PendingSendBytes && !m_ReadingStream) m_SocketWork.reset ();
		// A FIN can cancel a queued send while a final reply is
		// still being forwarded. Let the read side finish that reply.
		if (!CanSendStreamData ()) return;
		if (error || sent != expected) return Terminate ();
		Receive ();
	}

	void I2PTunnelConnection::HandleWrite (const boost::system::error_code & ecode)
	{
		auto admission = ListenerGuard ();
		m_WritingSocket = false;
		if (m_Listener) m_Listener->deadline.reset ();
		OnWriteCompleted ();
		if (m_Closed) return;
		if (ecode)
		{
			if (ecode != boost::asio::error::operation_aborted && ecode != boost::asio::error::bad_descriptor)
				LogPrint (eLogError, "I2PTunnel: Write error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			if (m_IRC) m_IRC->pendingWrite.clear ();
			StreamReceive ();
		}
	}

	void I2PTunnelConnection::StreamReceive ()
	{
		auto admission = ListenerGuard ();
		if (m_Closed || !m_Stream || m_ReadingStream || m_WritingSocket) return;
		if (!m_Socket) return Terminate ();
		m_ReadingStream = true;
		try
		{
			KeepTransferExecutorsRunning ();
			// AsyncReceive drains a closed stream before reporting EOF.
			// Each read posts to the destination, including parser retries
			// that consume a chunk without starting a local socket write.
			m_Stream->AsyncReceive (boost::asio::buffer (GetStreamBuffer (), I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE),
				[weak = weak_from_this (), data = m_StreamBuffer] (
					const boost::system::error_code & ec, size_t count)
				{
					auto tunnel = weak.lock ();
					if (!tunnel) return;
					auto lock = tunnel->ListenerGuard ();
					if (tunnel->IsClosed ()) return;
					try
					{
						if (tunnel->m_SubmissionCheckpointForTesting) tunnel->m_SubmissionCheckpointForTesting ();
						boost::asio::dispatch (tunnel->m_Socket->get_executor (),
							[weak, data, ec, count]
							{
								if (auto self = weak.lock (); self && self->m_StreamBuffer == data)
									self->HandleStreamReceive (ec, count);
							});
					}
					catch (...)
					{
						tunnel->Terminate ();
					}
				},
				I2P_TUNNEL_CONNECTION_MAX_IDLE);
		}
		catch (const std::exception &)
		{
			m_ReadingStream = false;
			Terminate ();
		}
	}

	void I2PTunnelConnection::HandleStreamReceive (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto admission = ListenerGuard ();
		m_ReadingStream = false;
		if (!m_PendingSendBytes) m_SocketWork.reset ();
		if (m_Closed || !m_Stream) return;
		if (bytes_transferred > I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE) return Terminate ();
		if (bytes_transferred)
			return Write (GetStreamBuffer (), bytes_transferred);
		if (ecode == boost::asio::error::operation_aborted) return Terminate ();
		if (ecode == boost::asio::error::timed_out && m_Stream->IsOpen ()) return StreamReceive ();
		if (ecode && ecode != boost::asio::error::eof)
			LogPrint (eLogError, "I2PTunnel: Stream read error: ", ecode.message ());
		OnConnectionEnded ();
		Terminate ();
	}

	void I2PTunnelConnection::Write (const uint8_t * buf, size_t len)
	{
		auto admission = ListenerGuard ();
		if (m_Closed) return;
		if (m_WritingSocket || !buf || !len) return Terminate ();
		if (m_IRC)
		{
			auto & filtered = m_IRC->pendingWrite;
			m_IRC->writeStarted = IRCClientFilter::Clock::now ();
			if (!m_IRC->incoming.Feed ({ reinterpret_cast<const char *> (buf), len }, filtered, m_IRC->writeStarted))
				return Terminate ();
			if (filtered.empty ()) return StreamReceive ();
			buf = reinterpret_cast<const uint8_t *> (filtered.data ());
			len = filtered.size ();
		}
		m_WritingSocket = true;
		try
		{
			if (m_Listener)
			{
				using Timer = boost::asio::steady_timer;
				auto timer = std::make_shared<Timer> (m_Listener->stream.get_executor (), std::chrono::seconds (60));
				timer->async_wait (
					[weak = weak_from_this (), active = std::weak_ptr<Timer> (timer)] (
						const boost::system::error_code & ec)
					{
						if (ec) return;
						if (auto self = weak.lock ())
						{
							auto lock = self->ListenerGuard ();
							if (auto wait = active.lock (); wait && self->m_Listener->deadline == wait)
								self->Terminate ();
						}
					});
				m_Listener->deadline = std::move (timer);
				boost::asio::async_write (m_Listener->stream, boost::asio::buffer (buf, len),
					std::bind (&I2PTunnelConnection::HandleWrite, shared_from_this (), std::placeholders::_1));
			}
			else if (m_SSL)
				boost::asio::async_write (*m_SSL, boost::asio::buffer (buf, len), boost::asio::transfer_all (),
					std::bind (&I2PTunnelConnection::HandleWrite, shared_from_this (), std::placeholders::_1));
			else
				boost::asio::async_write (*m_Socket, boost::asio::buffer (buf, len), boost::asio::transfer_all (),
					std::bind (&I2PTunnelConnection::HandleWrite, shared_from_this (), std::placeholders::_1));
		}
		catch (const std::exception &)
		{
			m_WritingSocket = false;
			return Terminate ();
		}
		auto owner = GetOwner ();
		if (owner) owner->UpdateLastActivityTime ();
	}

	void I2PTunnelConnection::HandleConnect (const boost::system::error_code & ecode)
	{
		auto admission = ListenerGuard ();
		if (m_Closed) return;
		if (ecode)
		{
			if (m_BackendTLS) m_BackendTLS->Record (BackendTLSObservation::Result::Connect);
			LogPrint (eLogError, "I2PTunnel: Connect error to ", m_RemoteEndpoint, " : ", ecode.message ());
			Terminate ();
		}
		else
		{
			LogPrint (eLogDebug, "I2PTunnel: Connected to ", m_RemoteEndpoint);
			if (m_SSL)
			{
				try
				{
					auto timer = std::make_shared<boost::asio::steady_timer> (
						m_Socket->get_executor (), std::chrono::seconds (15));
					m_HandshakePending = true;
					timer->async_wait (
						[weak = weak_from_this ()] (const boost::system::error_code & error)
						{
							if (error) return;
							if (auto self = weak.lock (); self && self->m_HandshakePending.exchange (false))
							{
								self->m_BackendTLS->Record (BackendTLSObservation::Result::Timeout);
								self->Terminate ();
							}
						});
					m_SSL->async_handshake (boost::asio::ssl::stream_base::client,
						[self = shared_from_this (), timer] (const boost::system::error_code & error)
						{
							// The last timer owner cancels the disposable wait.
							(void)timer;
							self->HandleHandshake (error);
						});
				}
				catch (...)
				{
					m_BackendTLS->Record (BackendTLSObservation::Result::Setup);
					Terminate ();
				}
			}
			else
				Established ();
		}
	}

	void I2PTunnelConnection::HandleHandshake (const boost::system::error_code & ecode)
	{
		auto admission = ListenerGuard ();
		if (!m_HandshakePending.exchange (false) || m_Closed) return;
		if (!m_BackendTLS->Finish (m_SSL->native_handle (), !ecode))
		{
			LogPrint (eLogError, "I2PTunnel: Backend TLS handshake failed");
			Terminate ();
		}
		else
		{
			LogPrint (eLogDebug, "I2PTunnel: SSL connected");
			Established ();
		}
	}

	void I2PTunnelConnection::Established ()
	{
		StreamReceive ();
		Receive ();
	}

	void I2PClientTunnelConnectionHTTP::Write (const uint8_t * buf, size_t len)
	{
		if (m_RequestHeader.State () == I2PTunnelHTTPHeader::Result::Complete)
		{
			I2PTunnelConnection::Write (buf, len);
			return;
		}
		switch (m_RequestHeader.Feed ({ reinterpret_cast<const char *> (buf), len }))
		{
		case I2PTunnelHTTPHeader::Result::Complete:
		{
			const auto & output = m_RequestHeader.Output ();
			// The parser owns this output until connection destruction. It is
			// never mutated after completion, including by response parsing.
			I2PTunnelConnection::Write (reinterpret_cast<const uint8_t *> (output.data ()), output.size ());
			break;
		}
		case I2PTunnelHTTPHeader::Result::Incomplete: StreamReceive (); break;
		case I2PTunnelHTTPHeader::Result::Rejected:
			LogPrint (eLogError, "I2PTunnel: HTTP request header exceeds bounds");
			Terminate ();
			break;
		}
	}

	void I2PHTTPServerSession::AddAction (
		std::vector<I2PHTTPServerAction> & actions, I2PHTTPServerActionType type, std::string data)
	{
		actions.push_back (I2PHTTPServerAction { type, std::move (data) });
	}

	void I2PHTTPServerSession::AddErrorResponse (
		std::vector<I2PHTTPServerAction> & actions, int status, std::string_view reason)
	{
		std::string response = "HTTP/1.1 " + std::to_string (status) + " " + std::string (reason)
			+ "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
		AddAction (actions, I2PHTTPServerActionType::WriteClient, std::move (response));
	}

	I2PHTTPServerSession::I2PHTTPServerSession (std::string host, std::string identity, bool keepAlive,
		I2PHTTPServerPolicyGate policy, std::shared_ptr<HTTPGzipStats> gzipStats)
		: m_Host (std::move (host))
		, m_Identity (std::move (identity))
		, m_KeepAliveEnabled (keepAlive)
		, m_Policy (std::move (policy))
		, m_GzipStats (std::move (gzipStats))
	{
	}

	I2PHTTPServerSession::~I2PHTTPServerSession () = default;

	void I2PHTTPServerSession::ClearResponseState ()
	{
		m_ResponseStarted = false;
		m_ResponseBodyMode = I2PHTTPServerBodyMode::NoBody;
		m_ResponseRemaining = 0;
		m_ResponseChunked.reset ();
		m_ResponseReusable = false;
		m_Gzip.reset ();
		m_CompressionActive = false;
		m_GzipDone = false;
		m_ResponseHeader.reset ();
	}

	void I2PHTTPServerSession::ResetRequestState ()
	{
		m_RequestBodyKind = RequestBodyKind::None;
		m_RequestBodyRemaining = 0;
		m_RequestBodyComplete = true;
		m_RequestChunked.reset ();
		m_RequestHeaderSent = false;
		m_RequestKeepAlive = false;
		m_RequestHead = false;
		m_RequestUpgrade = false;
		m_UseGzip = false;
		m_RequestHeaderOutput.clear ();
		m_DeferredClient.clear ();
		m_KeepAliveNext = false;
		m_ResponseComplete = false;
		ClearResponseState ();
		m_RequestHeader.emplace (I2PTunnelHTTPHeader::Mode::ServerRequest, m_Host, m_Identity);
		m_ResponseHeader.emplace (I2PTunnelHTTPHeader::Mode::ServerResponse);
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::StartNextRequest ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed) return actions;
		if (m_RequestsStarted >= I2P_TUNNEL_HTTP_MAX_REQUESTS)
		{
			AddAction (actions, I2PHTTPServerActionType::CloseClient);
			m_Phase = Phase::Closed;
			return actions;
		}
		ResetRequestState ();
		++m_RequestSerial;
		++m_RequestsStarted;
		m_Phase = Phase::RequestHeader;
		if (!m_Pending.empty ())
		{
			std::string pending;
			pending.swap (m_Pending);
			auto more = FeedClient (pending);
			for (auto & action : more) actions.push_back (std::move (action));
		}
		else
			AddAction (actions, I2PHTTPServerActionType::RequestClientData);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::Start ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase != Phase::Idle) return actions;
		return StartNextRequest ();
	}

	void I2PHTTPServerSession::FailClose (std::vector<I2PHTTPServerAction> & actions)
	{
		if (m_Phase == Phase::Closed) return;
		AddAction (actions, I2PHTTPServerActionType::CloseBackend);
		AddAction (actions, I2PHTTPServerActionType::CloseClient);
		m_Phase = Phase::Closed;
		m_Pending.clear ();
		m_DeferredClient.clear ();
		m_RequestHeaderOutput.clear ();
		m_RequestHeader.reset ();
		m_ResponseChunked.reset ();
		m_RequestChunked.reset ();
		m_Gzip.reset ();
	}

	void I2PHTTPServerSession::EmitErrorAndClose (
		int status, std::string_view reason, std::vector<I2PHTTPServerAction> & actions)
	{
		AddErrorResponse (actions, status, reason);
		AddAction (actions, I2PHTTPServerActionType::CloseClient);
		m_Phase = Phase::Closed;
		m_Pending.clear ();
		m_DeferredClient.clear ();
		m_RequestHeaderOutput.clear ();
		m_RequestHeader.reset ();
		m_ResponseChunked.reset ();
		m_RequestChunked.reset ();
		m_Gzip.reset ();
	}

	bool I2PHTTPServerSession::HandleClientHeaderComplete (std::vector<I2PHTTPServerAction> & actions)
	{
		if (!m_RequestHeader) return false;
		auto & parser = *m_RequestHeader;
		std::string header (parser.HeaderOutput ());
		std::string trailing (parser.Trailing ());
		const auto decision = m_Policy ? m_Policy (header) : I2PHTTPServerPolicyDecision::eAllow;
		if (decision == I2PHTTPServerPolicyDecision::eForbidden)
		{
			EmitErrorAndClose (403, "Forbidden", actions);
			return false;
		}
		if (decision == I2PHTTPServerPolicyDecision::eTooManyRequests)
		{
			EmitErrorAndClose (429, "Too Many Requests", actions);
			return false;
		}
		m_RequestHeaderOutput = std::move (header);
		m_RequestKeepAlive = m_KeepAliveEnabled && parser.RequestKeepAliveEligible ();
		m_RequestHead = parser.RequestMethod () == "HEAD";
		m_RequestUpgrade = parser.RequestHasConnectionUpgrade ();
		m_UseGzip = !m_RequestHead && !m_RequestUpgrade && m_GzipStats && m_GzipStats->enabled.load ()
			&& parser.GzipRequested ();
		if (parser.RequestIsChunked ())
		{
			m_RequestBodyKind = RequestBodyKind::Chunked;
			m_RequestChunked.emplace ();
			m_RequestBodyComplete = false;
		}
		else if (auto length = parser.RequestContentLength (); length && *length > 0)
		{
			m_RequestBodyKind = RequestBodyKind::ContentLength;
			m_RequestBodyRemaining = *length;
			m_RequestBodyComplete = false;
		}
		else
		{
			m_RequestBodyKind = RequestBodyKind::None;
			m_RequestBodyComplete = true;
		}
		if (m_RequestBodyKind != RequestBodyKind::None || m_RequestUpgrade) m_RequestKeepAlive = false;
		if (trailing.size () > I2P_TUNNEL_HTTP_MAX_PIPELINE_BYTES)
		{
			FailClose (actions);
			return false;
		}
		if (m_RequestBodyKind == RequestBodyKind::None)
		{
			// Coalesced bytes are the next request, never a raw body prefix.
			m_Pending = std::move (trailing);
		}
		else
		{
			if (m_RequestBodyKind == RequestBodyKind::ContentLength)
			{
				if (trailing.size () > m_RequestBodyRemaining)
				{
					FailClose (actions);
					return false;
				}
			}
			else
			{
				I2PHTTPChunkedTracker scratch;
				const auto result = scratch.Feed (trailing);
				if (result == I2PHTTPChunkedTracker::Result::Rejected
					|| (scratch.Complete () && scratch.Consumed () != trailing.size ()))
				{
					FailClose (actions);
					return false;
				}
			}
			m_DeferredClient = std::move (trailing);
		}
		m_Phase = Phase::BackendConnecting;
		AddAction (actions, I2PHTTPServerActionType::OpenBackend);
		return true;
	}

	bool I2PHTTPServerSession::AppendRequestBody (std::string_view input, std::vector<I2PHTTPServerAction> & actions)
	{
		if (m_RequestBodyKind == RequestBodyKind::None) return true;
		if (m_RequestBodyKind == RequestBodyKind::ContentLength)
		{
			if (input.size () > m_RequestBodyRemaining) return false;
			if (!input.empty ()) AddAction (actions, I2PHTTPServerActionType::WriteBackend, std::string (input));
			m_RequestBodyRemaining -= input.size ();
			if (!m_RequestBodyRemaining) m_RequestBodyComplete = true;
			return true;
		}
		if (!m_RequestChunked) return false;
		if (input.empty ()) return true;
		const auto result = m_RequestChunked->Feed (input);
		if (result == I2PHTTPChunkedTracker::Result::Rejected) return false;
		const size_t consumed = m_RequestChunked->Consumed ();
		if (consumed < input.size ()) return false;
		if (consumed)
			AddAction (actions, I2PHTTPServerActionType::WriteBackend, std::string (input.substr (0, consumed)));
		if (m_RequestChunked->Complete ()) m_RequestBodyComplete = true;
		return true;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnBackendConnected ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase != Phase::BackendConnecting) return actions;
		std::vector<I2PHTTPServerAction> bodyActions;
		bool ok = true;
		if (m_RequestBodyKind != RequestBodyKind::None && !m_DeferredClient.empty ())
			ok = AppendRequestBody (m_DeferredClient, bodyActions);
		m_DeferredClient.clear ();
		if (!ok)
		{
			FailClose (actions);
			return actions;
		}
		AddAction (actions, I2PHTTPServerActionType::WriteBackend, std::move (m_RequestHeaderOutput));
		m_RequestHeaderOutput.clear ();
		for (auto & action : bodyActions) actions.push_back (std::move (action));
		m_RequestHeaderSent = true;
		m_Phase = Phase::Active;
		if (m_RequestBodyKind != RequestBodyKind::None && !m_RequestBodyComplete)
			AddAction (actions, I2PHTTPServerActionType::RequestClientData);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::FeedClient (std::string_view input)
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed || m_Phase == Phase::Idle) return actions;
		if (m_Phase == Phase::Upgraded)
		{
			if (!input.empty ()) AddAction (actions, I2PHTTPServerActionType::WriteBackend, std::string (input));
			return actions;
		}
		if (m_Phase == Phase::WaitingClientFlush)
		{
			if (m_KeepAliveNext && input.size () <= I2P_TUNNEL_HTTP_MAX_PIPELINE_BYTES - m_Pending.size ())
				m_Pending.append (input);
			return actions;
		}
		if (m_Phase == Phase::BackendConnecting)
		{
			auto & target = m_RequestBodyKind == RequestBodyKind::None ? m_Pending : m_DeferredClient;
			if (input.size () > I2P_TUNNEL_HTTP_MAX_PIPELINE_BYTES - target.size ())
			{
				FailClose (actions);
				return actions;
			}
			target.append (input);
			return actions;
		}
		if (m_Phase == Phase::RequestHeader)
		{
			if (!m_RequestHeader) return actions;
			switch (m_RequestHeader->Feed (input))
			{
			case I2PTunnelHTTPHeader::Result::Incomplete:
				if (!input.empty ()) AddAction (actions, I2PHTTPServerActionType::RequestClientData);
				return actions;
			case I2PTunnelHTTPHeader::Result::Rejected:
				AddAction (actions, I2PHTTPServerActionType::CloseClient);
				m_Phase = Phase::Closed;
				m_Pending.clear ();
				m_DeferredClient.clear ();
				m_RequestHeader.reset ();
				return actions;
			case I2PTunnelHTTPHeader::Result::Complete: HandleClientHeaderComplete (actions); return actions;
			}
		}
		if (m_Phase != Phase::Active) return actions;
		if (m_RequestBodyKind != RequestBodyKind::None && !m_RequestBodyComplete)
		{
			if (!AppendRequestBody (input, actions))
			{
				actions.clear ();
				FailClose (actions);
				return actions;
			}
			if (!m_RequestBodyComplete) AddAction (actions, I2PHTTPServerActionType::RequestClientData);
			return actions;
		}
		if (m_RequestBodyKind != RequestBodyKind::None)
		{
			// A request body connection is not reusable; bytes after the
			// declared body are ambiguous and must not reach a backend.
			FailClose (actions);
			return actions;
		}
		// Response is in progress or pending. Buffer bounded pipelined bytes;
		// never forward them to the backend outside a parsed request.
		if (input.size () > I2P_TUNNEL_HTTP_MAX_PIPELINE_BYTES - m_Pending.size ())
		{
			FailClose (actions);
			return actions;
		}
		m_Pending.append (input);
		return actions;
	}

	bool I2PHTTPServerSession::AppendResponseOutput (std::string_view input, std::vector<I2PHTTPServerAction> & actions)
	{
		if (input.empty ()) return true;
		if (m_UseGzip)
		{
			if (!m_Gzip) m_Gzip = std::make_unique<HTTPGzipFilter> ();
			if (!m_GzipStats)
			{
				FailClose (actions);
				return false;
			}
			switch (m_Gzip->Feed (input, true, m_GzipStats.get ()))
			{
			case HTTPGzipFilter::Result::Pass:
				AddAction (actions, I2PHTTPServerActionType::WriteClient, std::string (input));
				return true;
			case HTTPGzipFilter::Result::Pending:
				m_CompressionActive = true;
				m_ResponseReusable = false;
				return true;
			case HTTPGzipFilter::Result::Done:
				m_CompressionActive = true;
				m_ResponseReusable = false;
				m_GzipDone = true;
				AddAction (actions, I2PHTTPServerActionType::WriteClient, std::string (m_Gzip->Output ()));
				return true;
			case HTTPGzipFilter::Result::Reject: FailClose (actions); return false;
			}
		}
		AddAction (actions, I2PHTTPServerActionType::WriteClient, std::string (input));
		return true;
	}

	void I2PHTTPServerSession::CompleteResponse (std::vector<I2PHTTPServerAction> & actions)
	{
		if (m_Phase != Phase::Active) return;
		if (m_CompressionActive && !m_GzipDone)
		{
			FailClose (actions);
			return;
		}
		m_ResponseComplete = true;
		m_KeepAliveNext = m_ResponseReusable && !m_CompressionActive && !m_RequestUpgrade && m_RequestBodyComplete
			&& m_RequestsStarted < I2P_TUNNEL_HTTP_MAX_REQUESTS;
		AddAction (actions, I2PHTTPServerActionType::CloseBackend);
		m_Phase = Phase::WaitingClientFlush;
	}

	bool I2PHTTPServerSession::ProcessResponseHeader (
		std::vector<I2PHTTPServerAction> & actions, std::string_view trailing)
	{
		if (!m_ResponseHeader) return false;
		auto & header = *m_ResponseHeader;
		const int status = header.ResponseStatus ();
		const bool upgrade = m_RequestUpgrade && status == 101 && header.ResponseHasConnectionUpgrade ();
		m_ResponseStarted = true;
		if (upgrade)
		{
			std::string output (header.HeaderOutput ());
			AddAction (actions, I2PHTTPServerActionType::WriteClient, std::move (output));
			if (!trailing.empty ()) AddAction (actions, I2PHTTPServerActionType::WriteClient, std::string (trailing));
			if (!m_Pending.empty ())
			{
				AddAction (actions, I2PHTTPServerActionType::WriteBackend, std::move (m_Pending));
				m_Pending.clear ();
			}
			m_ResponseReusable = false;
			m_ResponseBodyMode = I2PHTTPServerBodyMode::NoBody;
			m_Phase = Phase::Upgraded;
			AddAction (actions, I2PHTTPServerActionType::RequestClientData);
			return true;
		}
		m_ResponseBodyMode = header.ResponseBodyMode (m_RequestHead);
		m_ResponseRemaining = 0;
		m_ResponseChunked.reset ();
		if (m_ResponseBodyMode == I2PHTTPServerBodyMode::ContentLength)
			m_ResponseRemaining = header.ResponseContentLength ().value_or (0);
		else if (m_ResponseBodyMode == I2PHTTPServerBodyMode::Chunked)
			m_ResponseChunked.emplace ();
		m_ResponseReusable = m_RequestKeepAlive && header.ResponseKeepAliveEligible () && !m_RequestUpgrade;
		std::string output (header.HeaderOutput ());
		if (!header.ResponseOutputHasConnectionClose () && !header.ResponseHasConnectionUpgrade ()
			&& !m_ResponseReusable)
		{
			if (!InsertHTTPConnectionClose (output))
			{
				FailClose (actions);
				return false;
			}
		}
		if (m_UseGzip) m_Gzip = std::make_unique<HTTPGzipFilter> ();
		if (!AppendResponseOutput (output, actions)) return false;
		if (!trailing.empty () || m_ResponseBodyMode == I2PHTTPServerBodyMode::NoBody
			|| (m_ResponseBodyMode == I2PHTTPServerBodyMode::ContentLength && !m_ResponseRemaining))
			return ProcessResponseBody (trailing, actions);
		return true;
	}

	bool I2PHTTPServerSession::ProcessResponseBody (std::string_view input, std::vector<I2PHTTPServerAction> & actions)
	{
		switch (m_ResponseBodyMode)
		{
		case I2PHTTPServerBodyMode::NoBody:
			if (!input.empty ())
			{
				FailClose (actions);
				return false;
			}
			CompleteResponse (actions);
			return true;
		case I2PHTTPServerBodyMode::ContentLength:
			if (!m_ResponseRemaining)
			{
				if (!input.empty ())
				{
					FailClose (actions);
					return false;
				}
				CompleteResponse (actions);
				return true;
			}
			if (input.empty ()) return true;
			if (input.size () > m_ResponseRemaining)
			{
				FailClose (actions);
				return false;
			}
			if (!AppendResponseOutput (input, actions)) return false;
			m_ResponseRemaining -= input.size ();
			if (!m_ResponseRemaining) CompleteResponse (actions);
			return true;
		case I2PHTTPServerBodyMode::Chunked:
			if (input.empty ()) return true;
			if (!m_ResponseChunked)
			{
				FailClose (actions);
				return false;
			}
			{
				const auto result = m_ResponseChunked->Feed (input);
				if (result == I2PHTTPChunkedTracker::Result::Rejected)
				{
					FailClose (actions);
					return false;
				}
				const size_t consumed = m_ResponseChunked->Consumed ();
				if (consumed < input.size ())
				{
					FailClose (actions);
					return false;
				}
				if (consumed && !AppendResponseOutput (input.substr (0, consumed), actions)) return false;
				if (m_ResponseChunked->Complete ()) CompleteResponse (actions);
				return true;
			}
		case I2PHTTPServerBodyMode::CloseDelimited:
			if (!AppendResponseOutput (input, actions)) return false;
			return true;
		}
		return false;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::FeedBackend (std::string_view input)
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed || m_Phase == Phase::WaitingClientFlush || m_Phase == Phase::Idle) return actions;
		if (m_Phase == Phase::Upgraded)
		{
			if (!input.empty ()) AddAction (actions, I2PHTTPServerActionType::WriteClient, std::string (input));
			return actions;
		}
		if (m_Phase != Phase::Active) return actions;
		if (!m_ResponseStarted)
		{
			if (!m_ResponseHeader) return actions;
			switch (m_ResponseHeader->Feed (input))
			{
			case I2PTunnelHTTPHeader::Result::Incomplete: return actions;
			case I2PTunnelHTTPHeader::Result::Rejected: FailClose (actions); return actions;
			case I2PTunnelHTTPHeader::Result::Complete:
			{
				std::string trailing (m_ResponseHeader->Trailing ());
				ProcessResponseHeader (actions, trailing);
				return actions;
			}
			}
		}
		ProcessResponseBody (input, actions);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnBackendEof ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed || m_Phase == Phase::WaitingClientFlush || m_Phase == Phase::Idle
			|| m_Phase == Phase::RequestHeader || m_Phase == Phase::BackendConnecting)
			return actions;
		if (m_Phase == Phase::Upgraded)
		{
			AddAction (actions, I2PHTTPServerActionType::CloseBackend);
			m_KeepAliveNext = false;
			m_Phase = Phase::WaitingClientFlush;
			return actions;
		}
		if (m_Phase != Phase::Active) return actions;
		if (!m_ResponseStarted)
		{
			FailClose (actions);
			return actions;
		}
		if (m_ResponseBodyMode == I2PHTTPServerBodyMode::CloseDelimited && !m_ResponseComplete)
			CompleteResponse (actions);
		else
			FailClose (actions);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnBackendFailure ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed || m_Phase == Phase::Idle || m_Phase == Phase::RequestHeader) return actions;
		FailClose (actions);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnClientEof ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed || m_Phase == Phase::Idle) return actions;
		if (m_Phase == Phase::RequestHeader)
		{
			AddAction (actions, I2PHTTPServerActionType::CloseClient);
			m_Phase = Phase::Closed;
			m_Pending.clear ();
			m_DeferredClient.clear ();
			m_RequestHeader.reset ();
			return actions;
		}
		FailClose (actions);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnHeaderTimeout ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase != Phase::RequestHeader) return actions;
		if (m_RequestsStarted <= 1)
			EmitErrorAndClose (408, "Request Timeout", actions);
		else
		{
			AddAction (actions, I2PHTTPServerActionType::CloseClient);
			m_Phase = Phase::Closed;
			m_Pending.clear ();
			m_DeferredClient.clear ();
			m_RequestHeader.reset ();
		}
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnIoTimeout ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase == Phase::Closed || m_Phase == Phase::Idle) return actions;
		FailClose (actions);
		return actions;
	}

	std::vector<I2PHTTPServerAction> I2PHTTPServerSession::OnClientWritesDrained ()
	{
		std::vector<I2PHTTPServerAction> actions;
		if (m_Phase != Phase::WaitingClientFlush) return actions;
		if (m_KeepAliveNext) return StartNextRequest ();
		AddAction (actions, I2PHTTPServerActionType::CloseClient);
		m_Phase = Phase::Closed;
		m_Pending.clear ();
		m_DeferredClient.clear ();
		return actions;
	}

	I2PServerTunnelConnectionHTTP::I2PServerTunnelConnectionHTTP (std::shared_ptr<I2PService> owner,
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target,
		const std::string & host, const std::string & XI2P, std::shared_ptr<boost::asio::ssl::context> sslCtx,
		std::shared_ptr<I2PServerTunnelHTTPPolicy> policy, bool keepAlive)
		: I2PTunnelConnection (owner, stream, target, nullptr)
		, m_Policy (std::move (policy))
		, m_Host (host)
		, m_Identity (XI2P)
		, m_Target (target)
		, m_SSLCtx (std::move (sslCtx))
		, m_KeepAlive (keepAlive)
	{
		auto policyGate
			= [policy = m_Policy, weakStream = std::weak_ptr<i2p::stream::Stream> (stream)] (std::string_view header)
		{
			if (!policy) return I2PHTTPServerPolicyDecision::eAllow;
			auto peerStream = weakStream.lock ();
			auto origin = peerStream ? peerStream->GetRemoteIdentity () : nullptr;
			switch (
				policy->Check (header, i2p::util::GetMonotonicSeconds (), origin ? &origin->GetIdentHash () : nullptr))
			{
			case I2PServerTunnelRequestDecision::eForbidden: return I2PHTTPServerPolicyDecision::eForbidden;
			case I2PServerTunnelRequestDecision::eTooManyRequests: return I2PHTTPServerPolicyDecision::eTooManyRequests;
			case I2PServerTunnelRequestDecision::eAllow: break;
			}
			return I2PHTTPServerPolicyDecision::eAllow;
		};
		std::shared_ptr<HTTPGzipStats> stats;
		if (auto service = GetOwner ()) stats = service->HTTPCompression ();
		m_Session = std::make_unique<I2PHTTPServerSession> (
			m_Host, m_Identity, m_KeepAlive, std::move (policyGate), std::move (stats));
	}

	I2PServerTunnelConnectionHTTP::~I2PServerTunnelConnectionHTTP ()
	{
		m_Terminated = true;
		CloseBackend ();
	}

	void I2PServerTunnelConnectionHTTP::Connect (bool isUniqueLocal)
	{
		m_UniqueLocal = isUniqueLocal;
		m_LocalAddress.reset ();
		StartHttpSession ();
	}

	void I2PServerTunnelConnectionHTTP::Connect (const boost::asio::ip::address & localAddress)
	{
		m_LocalAddress = localAddress;
		m_UniqueLocal = false;
		StartHttpSession ();
	}

	void I2PServerTunnelConnectionHTTP::StartHttpSession ()
	{
		if (m_SessionStarted || m_Terminated || !m_Session) return;
		m_SessionStarted = true;
		ExecuteActions (m_Session->Start ());
	}

	void I2PServerTunnelConnectionHTTP::Established ()
	{
		// The HTTP connection opens a fresh backend per request.
	}

	void I2PServerTunnelConnectionHTTP::OnConnectionEnded ()
	{
		if (m_Terminated || !m_Session) return;
		ExecuteActions (m_Session->OnClientEof ());
	}

	void I2PServerTunnelConnectionHTTP::Terminate ()
	{
		if (m_Terminated) return;
		m_Terminated = true;
		m_ClientReadWanted = false;
		m_CloseClientAfterDrain = false;
		m_HeaderTimer.reset ();
		m_ResponseTimer.reset ();
		m_IoTimer.reset ();
		CloseBackend ();
		m_ClientWriteQueue.clear ();
		m_ClientWriteActive.reset ();
		m_ClientQueuedBytes = 0;
		m_Session.reset ();
		I2PTunnelConnection::Terminate ();
	}

	void I2PServerTunnelConnectionHTTP::Write (const uint8_t * buf, size_t len)
	{
		m_StreamReadActive = false;
		if (m_Terminated || !m_Session) return;
		const std::string_view input
			= len && buf ? std::string_view (reinterpret_cast<const char *> (buf), len) : std::string_view { };
		ExecuteActions (m_Session->FeedClient (input));
	}

	void I2PServerTunnelConnectionHTTP::WriteToStream (const uint8_t * buf, size_t len)
	{
		if (m_Terminated || !m_Session || !buf || !len) return;
		ExecuteActions (m_Session->FeedBackend (std::string_view (reinterpret_cast<const char *> (buf), len)));
	}

	void I2PServerTunnelConnectionHTTP::ExecuteActions (std::vector<I2PHTTPServerAction> actions)
	{
		if (m_Terminated) return;
		for (auto & action : actions)
		{
			if (m_Terminated) break;
			switch (action.type)
			{
			case I2PHTTPServerActionType::OpenBackend: OpenBackend (); break;
			case I2PHTTPServerActionType::WriteBackend: QueueBackendWrite (std::move (action.data)); break;
			case I2PHTTPServerActionType::WriteClient: QueueClientWrite (std::move (action.data)); break;
			case I2PHTTPServerActionType::CloseBackend: CloseBackend (); break;
			case I2PHTTPServerActionType::CloseClient:
				m_CloseClientAfterDrain = true;
				m_ClientReadWanted = false;
				CloseBackend ();
				break;
			case I2PHTTPServerActionType::RequestClientData: m_ClientReadWanted = true; break;
			}
		}
		if (m_Terminated) return;
		UpdateDeadlines ();
		PumpBackendWrites ();
		PumpClientWrites ();
		RequestClientRead ();
		OnClientWritesDrained ();
	}

	void I2PServerTunnelConnectionHTTP::OpenBackend ()
	{
		CloseBackend ();
		if (m_Terminated) return;
		auto owner = GetOwner ();
		auto stream = GetStream ();
		if (!owner || !stream) return Terminate ();
		auto backend = std::make_shared<BackendContext> (owner->GetService (), ++m_BackendGeneration);
		m_Backend = backend;
		boost::system::error_code ec;
		const auto protocol = m_Target.address ().is_v6 () ? boost::asio::ip::tcp::v6 () : boost::asio::ip::tcp::v4 ();
		bool opened = false;
#ifdef __linux__
		if (!m_LocalAddress && m_UniqueLocal && m_Target.address ().is_loopback ())
		{
			auto identity = stream->GetRemoteIdentity ();
			if (!identity) return Terminate ();
			const auto ident = identity->GetIdentHash ();
			if (m_Target.address ().is_v4 ())
			{
				backend->socket->open (boost::asio::ip::tcp::v4 (), ec);
				if (!ec)
				{
					MapToLoopback (backend->socket, ident, true);
					opened = true;
				}
			}
			else if (m_Target.address ().is_v6 ())
			{
				backend->socket->open (boost::asio::ip::tcp::v6 (), ec);
				if (!ec)
				{
					MapToLoopback (backend->socket, ident, false);
					opened = true;
				}
			}
			else
				return Terminate ();
		}
#else
		(void)opened;
#endif
		if (!opened && !ec)
		{
			if (m_LocalAddress)
			{
				backend->socket->open (protocol, ec);
				if (ec)
				{
					LogPrint (eLogError, "I2PTunnel: Can't open HTTP backend socket: ", ec.message ());
					return Terminate ();
				}
				backend->socket->bind (boost::asio::ip::tcp::endpoint (*m_LocalAddress, 0), ec);
				if (ec)
				{
					LogPrint (eLogError, "I2PTunnel: Can't bind HTTP backend socket: ", ec.message ());
					return Terminate ();
				}
			}
			else
			{
				backend->socket->open (protocol, ec);
				if (ec)
				{
					LogPrint (eLogError, "I2PTunnel: Can't open HTTP backend socket: ", ec.message ());
					return Terminate ();
				}
			}
		}
		else if (ec)
		{
			LogPrint (eLogError, "I2PTunnel: Can't open HTTP backend socket: ", ec.message ());
			return Terminate ();
		}
		I2PTunnelSetSocketOptions (backend->socket);
		if (m_SSLCtx)
		{
			auto server = dynamic_cast<I2PServerTunnel *> (owner.get ());
			backend->tls = server ? server->BackendTLS () : nullptr;
			if (!server || !backend->tls)
			{
				LogPrint (eLogError, "I2PTunnel: HTTP backend TLS is unavailable");
				return Terminate ();
			}
			backend->ssl = std::make_shared<boost::asio::ssl::stream<boost::asio::ip::tcp::socket &>> (
				*backend->socket, *m_SSLCtx);
			if (!server->ConfigureBackendTLS (backend->ssl->native_handle (), stream->GetLocalPort ()))
			{
				backend->tls->Record (BackendTLSObservation::Result::Setup);
				LogPrint (eLogError, "I2PTunnel: Unable to bind HTTP backend TLS identity");
				return Terminate ();
			}
		}
		backend->connecting = true;
		ArmIoTimer (std::chrono::seconds (15));
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		try
		{
			backend->socket->async_connect (m_Target,
				[weak, backend] (const boost::system::error_code & error)
				{
					if (auto base = weak.lock ())
						std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base)->HandleBackendConnected (
							backend, error);
				});
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "I2PTunnel: HTTP backend connect failed");
			Terminate ();
		}
	}

	void I2PServerTunnelConnectionHTTP::CloseBackend ()
	{
		auto backend = std::move (m_Backend);
		m_BackendWriteQueue.clear ();
		m_BackendWriteActive.reset ();
		m_BackendQueuedBytes = 0;
		if (!backend) return;
		backend->connecting = false;
		backend->handshaking = false;
		backend->reading = false;
		if (backend->socket && backend->socket->is_open ())
		{
			boost::system::error_code ignored;
			backend->socket->shutdown (boost::asio::ip::tcp::socket::shutdown_send, ignored);
			backend->socket->close (ignored);
		}
	}

	void I2PServerTunnelConnectionHTTP::FailBackend (std::string_view reason, bool tlsTimeout)
	{
		LogPrint (eLogError, "I2PTunnel: HTTP backend failure: ", reason);
		if (tlsTimeout && m_Backend && m_Backend->tls) m_Backend->tls->Record (BackendTLSObservation::Result::Timeout);
		if (m_Session)
			ExecuteActions (m_Session->OnBackendFailure ());
		else
			Terminate ();
	}

	void I2PServerTunnelConnectionHTTP::HandleBackendConnected (
		const std::shared_ptr<BackendContext> & backend, const boost::system::error_code & ecode)
	{
		if (m_Terminated || m_Backend != backend) return;
		backend->connecting = false;
		if (ecode)
		{
			if (backend->tls) backend->tls->Record (BackendTLSObservation::Result::Connect);
			LogPrint (eLogError, "I2PTunnel: HTTP backend connect error: ", ecode.message ());
			if (m_Session) ExecuteActions (m_Session->OnBackendFailure ());
			return;
		}
		if (backend->ssl)
		{
			backend->handshaking = true;
			ArmIoTimer (std::chrono::seconds (15));
			std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
			try
			{
				backend->ssl->async_handshake (boost::asio::ssl::stream_base::client,
					[weak, backend] (const boost::system::error_code & error)
					{
						if (auto base = weak.lock ())
							std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base)->HandleBackendHandshake (
								backend, error);
					});
			}
			catch (const std::exception &)
			{
				if (backend->tls) backend->tls->Record (BackendTLSObservation::Result::Setup);
				LogPrint (eLogError, "I2PTunnel: HTTP backend TLS handshake setup failed");
				if (m_Session)
					ExecuteActions (m_Session->OnBackendFailure ());
				else
					Terminate ();
			}
			return;
		}
		ArmIoTimer (I2P_TUNNEL_HTTP_IO_IDLE_TIMEOUT);
		if (m_Session) ExecuteActions (m_Session->OnBackendConnected ());
	}

	void I2PServerTunnelConnectionHTTP::HandleBackendHandshake (
		const std::shared_ptr<BackendContext> & backend, const boost::system::error_code & ecode)
	{
		if (m_Terminated || m_Backend != backend) return;
		backend->handshaking = false;
		if (!backend->tls || !backend->ssl || !backend->tls->Finish (backend->ssl->native_handle (), !ecode))
		{
			LogPrint (eLogError, "I2PTunnel: HTTP backend TLS handshake failed");
			if (m_Session) ExecuteActions (m_Session->OnBackendFailure ());
			return;
		}
		ArmIoTimer (I2P_TUNNEL_HTTP_IO_IDLE_TIMEOUT);
		if (m_Session) ExecuteActions (m_Session->OnBackendConnected ());
	}

	void I2PServerTunnelConnectionHTTP::QueueBackendWrite (std::string data)
	{
		if (m_Terminated || data.empty ()) return;
		if (!m_Backend)
		{
			Terminate ();
			return;
		}
		constexpr size_t MAX_BACKEND_QUEUE = 128 * 1024;
		const size_t activeBytes = m_BackendWriteActive ? m_BackendWriteActive->size () : 0;
		if (data.size () > MAX_BACKEND_QUEUE || m_BackendQueuedBytes + activeBytes > MAX_BACKEND_QUEUE - data.size ())
		{
			LogPrint (eLogError, "I2PTunnel: HTTP backend request buffer exceeded");
			Terminate ();
			return;
		}
		auto buffer = std::make_shared<std::string> (std::move (data));
		m_BackendQueuedBytes += buffer->size ();
		m_BackendWriteQueue.push_back (std::move (buffer));
		PumpBackendWrites ();
	}

	void I2PServerTunnelConnectionHTTP::PumpBackendWrites ()
	{
		if (m_Terminated || !m_Backend || m_Backend->connecting || m_Backend->handshaking || m_BackendWriteActive
			|| m_BackendWriteQueue.empty ())
			return;
		auto backend = m_Backend;
		auto buffer = std::move (m_BackendWriteQueue.front ());
		m_BackendWriteQueue.pop_front ();
		m_BackendQueuedBytes -= buffer->size ();
		m_BackendWriteActive = buffer;
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		auto handler = [weak, backend, buffer] (const boost::system::error_code & error, size_t bytes)
		{
			if (auto base = weak.lock ())
				std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base)->HandleBackendWrite (
					backend, buffer, error, bytes);
		};
		try
		{
			if (backend->ssl)
				boost::asio::async_write (
					*backend->ssl, boost::asio::buffer (buffer->data (), buffer->size ()), std::move (handler));
			else
				boost::asio::async_write (
					*backend->socket, boost::asio::buffer (buffer->data (), buffer->size ()), std::move (handler));
		}
		catch (const std::exception &)
		{
			m_BackendWriteActive.reset ();
			FailBackend ("write setup failed");
		}
	}

	void I2PServerTunnelConnectionHTTP::HandleBackendWrite (const std::shared_ptr<BackendContext> & backend,
		const std::shared_ptr<std::string> & buffer, const boost::system::error_code & ecode, size_t bytes)
	{
		if (m_Terminated || m_Backend != backend) return;
		if (m_BackendWriteActive == buffer) m_BackendWriteActive.reset ();
		if (ecode || bytes != buffer->size ())
		{
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogError, "I2PTunnel: HTTP backend write error: ", ecode.message ());
			FailBackend ("write failed");
			return;
		}
		ArmIoTimer (I2P_TUNNEL_HTTP_IO_IDLE_TIMEOUT);
		PumpBackendWrites ();
		RequestClientRead ();
		StartBackendRead ();
	}

	void I2PServerTunnelConnectionHTTP::StartBackendRead ()
	{
		if (m_Terminated || !m_Backend || m_Backend->connecting || m_Backend->handshaking || m_Backend->reading
			|| !m_Session || !m_Session->CanReadBackend () || m_CloseClientAfterDrain)
			return;
		constexpr size_t CLIENT_WRITE_HIGH_WATER = 64 * 1024;
		const size_t clientQueued = m_ClientQueuedBytes + (m_ClientWriteActive ? m_ClientWriteActive->size () : 0);
		if (clientQueued >= CLIENT_WRITE_HIGH_WATER) return;
		auto backend = m_Backend;
		backend->reading = true;
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		auto handler = [weak, backend] (const boost::system::error_code & error, size_t bytes)
		{
			if (auto base = weak.lock ())
				std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base)->HandleBackendRead (
					backend, error, bytes);
		};
		try
		{
			if (backend->ssl)
				backend->ssl->async_read_some (boost::asio::buffer (backend->readBuffer), std::move (handler));
			else
				backend->socket->async_read_some (boost::asio::buffer (backend->readBuffer), std::move (handler));
		}
		catch (const std::exception &)
		{
			backend->reading = false;
			FailBackend ("read setup failed");
		}
	}

	void I2PServerTunnelConnectionHTTP::HandleBackendRead (
		const std::shared_ptr<BackendContext> & backend, const boost::system::error_code & ecode, size_t bytes)
	{
		if (m_Terminated || m_Backend != backend) return;
		backend->reading = false;
		if (ecode)
		{
			if (ecode == boost::asio::error::eof)
			{
				if (m_Session) ExecuteActions (m_Session->OnBackendEof ());
				return;
			}
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogError, "I2PTunnel: HTTP backend read error: ", ecode.message ());
			FailBackend ("read failed");
			return;
		}
		if (!bytes) return StartBackendRead ();
		ArmIoTimer (I2P_TUNNEL_HTTP_IO_IDLE_TIMEOUT);
		if (m_Session) ExecuteActions (m_Session->FeedBackend (std::string_view (backend->readBuffer.data (), bytes)));
		StartBackendRead ();
	}

	void I2PServerTunnelConnectionHTTP::QueueClientWrite (std::string data)
	{
		if (m_Terminated || data.empty ()) return;
		constexpr size_t MAX_CLIENT_QUEUE = 1024 * 1024;
		const size_t activeBytes = m_ClientWriteActive ? m_ClientWriteActive->size () : 0;
		if (data.size () > MAX_CLIENT_QUEUE || m_ClientQueuedBytes + activeBytes > MAX_CLIENT_QUEUE - data.size ())
		{
			Terminate ();
			return;
		}
		auto buffer = std::make_shared<std::string> (std::move (data));
		m_ClientQueuedBytes += buffer->size ();
		m_ClientWriteQueue.push_back (std::move (buffer));
	}

	void I2PServerTunnelConnectionHTTP::PumpClientWrites ()
	{
		if (m_Terminated || m_ClientWriteActive || m_ClientWriteQueue.empty ()) return;
		auto stream = GetStream ();
		if (!stream)
		{
			Terminate ();
			return;
		}
		auto buffer = std::move (m_ClientWriteQueue.front ());
		m_ClientWriteQueue.pop_front ();
		m_ClientQueuedBytes -= buffer->size ();
		m_ClientWriteActive = buffer;
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		try
		{
			stream->AsyncSend (reinterpret_cast<const uint8_t *> (buffer->data ()), buffer->size (),
				[weak, buffer] (const boost::system::error_code & error, size_t bytes)
				{
					if (auto base = weak.lock ())
						std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base)->HandleClientWrite (
							buffer, error, bytes);
				});
		}
		catch (const std::exception &)
		{
			m_ClientWriteActive.reset ();
			Terminate ();
		}
	}

	void I2PServerTunnelConnectionHTTP::HandleClientWrite (
		const std::shared_ptr<std::string> & buffer, const boost::system::error_code & ecode, size_t bytes)
	{
		if (m_Terminated) return;
		if (m_ClientWriteActive != buffer) return;
		m_ClientWriteActive.reset ();
		if (ecode || bytes != buffer->size ())
		{
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogError, "I2PTunnel: HTTP client write error: ", ecode.message ());
			Terminate ();
			return;
		}
		ArmIoTimer (I2P_TUNNEL_HTTP_IO_IDLE_TIMEOUT);
		PumpClientWrites ();
		StartBackendRead ();
		OnClientWritesDrained ();
	}

	void I2PServerTunnelConnectionHTTP::RequestClientRead ()
	{
		if (m_Terminated || !m_ClientReadWanted || m_StreamReadActive || m_CloseClientAfterDrain || !m_Session) return;
		constexpr size_t MAX_BACKEND_QUEUE = 128 * 1024;
		const size_t activeBytes = m_BackendWriteActive ? m_BackendWriteActive->size () : 0;
		if (m_Backend
			&& m_BackendQueuedBytes + activeBytes > MAX_BACKEND_QUEUE - I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE)
			return;
		auto stream = GetStream ();
		if (!stream) return;
		m_ClientReadWanted = false;
		m_StreamReadActive = true;
		StreamReceive ();
	}

	void I2PServerTunnelConnectionHTTP::MaybeNotifyClientDrained ()
	{
		if (m_Terminated || m_ClientWriteActive || !m_ClientWriteQueue.empty ()) return;
		if (m_CloseClientAfterDrain)
		{
			Terminate ();
			return;
		}
		if (m_Session && m_Session->WaitingClientFlush ()) ExecuteActions (m_Session->OnClientWritesDrained ());
	}

	void I2PServerTunnelConnectionHTTP::OnClientWritesDrained ()
	{
		MaybeNotifyClientDrained ();
	}

	void I2PServerTunnelConnectionHTTP::CancelHeaderTimer ()
	{
		m_HeaderTimer.reset ();
		++m_HeaderTimerToken;
		m_HeaderTimerSerial = 0;
	}

	void I2PServerTunnelConnectionHTTP::ArmHeaderTimer (std::chrono::seconds timeout)
	{
		CancelHeaderTimer ();
		auto owner = GetOwner ();
		if (!owner) return;
		auto timer = std::make_shared<boost::asio::steady_timer> (owner->GetService (), timeout);
		const uint64_t token = ++m_HeaderTimerToken;
		m_HeaderTimer = timer;
		m_HeaderTimerSerial = m_Session ? m_Session->RequestSerial () : 0;
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		std::weak_ptr<boost::asio::steady_timer> active = timer;
		timer->async_wait (
			[weak, active, token] (const boost::system::error_code & error)
			{
				if (error) return;
				auto base = weak.lock ();
				if (!base) return;
				auto self = std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base);
				if (self->m_HeaderTimer != active.lock () || self->m_HeaderTimerToken != token || self->m_Terminated)
					return;
				self->HandleHeaderTimeout ();
			});
	}

	void I2PServerTunnelConnectionHTTP::CancelResponseTimer ()
	{
		m_ResponseTimer.reset ();
		++m_ResponseTimerToken;
		m_ResponseTimerSerial = 0;
	}

	void I2PServerTunnelConnectionHTTP::ArmResponseTimer (std::chrono::seconds timeout)
	{
		CancelResponseTimer ();
		auto owner = GetOwner ();
		if (!owner) return;
		auto timer = std::make_shared<boost::asio::steady_timer> (owner->GetService (), timeout);
		const uint64_t token = ++m_ResponseTimerToken;
		m_ResponseTimer = timer;
		m_ResponseTimerSerial = m_Session ? m_Session->RequestSerial () : 0;
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		std::weak_ptr<boost::asio::steady_timer> active = timer;
		timer->async_wait (
			[weak, active, token] (const boost::system::error_code & error)
			{
				if (error) return;
				auto base = weak.lock ();
				if (!base) return;
				auto self = std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base);
				if (self->m_ResponseTimer != active.lock () || self->m_ResponseTimerToken != token
					|| self->m_Terminated)
					return;
				self->HandleResponseTimeout ();
			});
	}

	void I2PServerTunnelConnectionHTTP::CancelIoTimer ()
	{
		m_IoTimer.reset ();
		++m_IoTimerToken;
	}

	void I2PServerTunnelConnectionHTTP::ArmIoTimer (std::chrono::seconds timeout)
	{
		CancelIoTimer ();
		auto owner = GetOwner ();
		if (!owner) return;
		auto timer = std::make_shared<boost::asio::steady_timer> (owner->GetService (), timeout);
		const uint64_t token = ++m_IoTimerToken;
		m_IoTimer = timer;
		std::weak_ptr<I2PTunnelConnection> weak = weak_from_this ();
		std::weak_ptr<boost::asio::steady_timer> active = timer;
		timer->async_wait (
			[weak, active, token] (const boost::system::error_code & error)
			{
				if (error) return;
				auto base = weak.lock ();
				if (!base) return;
				auto self = std::static_pointer_cast<I2PServerTunnelConnectionHTTP> (base);
				if (self->m_IoTimer != active.lock () || self->m_IoTimerToken != token || self->m_Terminated) return;
				self->HandleIoTimeout ();
			});
	}

	void I2PServerTunnelConnectionHTTP::UpdateDeadlines ()
	{
		if (m_Terminated || !m_Session) return;
		const bool awaitingHeader = m_Session->AwaitingRequestHeader () && !m_CloseClientAfterDrain;
		if (!awaitingHeader)
			CancelHeaderTimer ();
		else if (m_HeaderTimerSerial != m_Session->RequestSerial () || !m_HeaderTimer)
			ArmHeaderTimer (m_Session->HeaderTimeout ());
		const bool awaitingResponse = m_Session->AwaitingResponseHeader () && !m_CloseClientAfterDrain;
		if (!awaitingResponse)
			CancelResponseTimer ();
		else if (m_ResponseTimerSerial != m_Session->RequestSerial () || !m_ResponseTimer)
			ArmResponseTimer (I2P_TUNNEL_HTTP_RESPONSE_HEADER_TIMEOUT);
		if (m_Session->AwaitingRequestHeader () && !m_Backend && !m_ClientWriteActive && m_ClientWriteQueue.empty ())
			CancelIoTimer ();
	}

	void I2PServerTunnelConnectionHTTP::HandleHeaderTimeout ()
	{
		m_HeaderTimer.reset ();
		++m_HeaderTimerToken;
		m_HeaderTimerSerial = 0;
		if (m_Terminated || !m_Session) return;
		LogPrint (eLogInfo, "I2PTunnel: HTTP request header timeout");
		ExecuteActions (m_Session->OnHeaderTimeout ());
	}

	void I2PServerTunnelConnectionHTTP::HandleResponseTimeout ()
	{
		m_ResponseTimer.reset ();
		++m_ResponseTimerToken;
		m_ResponseTimerSerial = 0;
		if (m_Terminated || !m_Session) return;
		LogPrint (eLogInfo, "I2PTunnel: HTTP response header timeout");
		ExecuteActions (m_Session->OnIoTimeout ());
	}

	void I2PServerTunnelConnectionHTTP::HandleIoTimeout ()
	{
		m_IoTimer.reset ();
		++m_IoTimerToken;
		if (m_Terminated) return;
		if (m_Backend && (m_Backend->connecting || m_Backend->handshaking))
		{
			FailBackend ("timeout", m_Backend->handshaking);
			return;
		}
		if (m_Session)
			ExecuteActions (m_Session->OnIoTimeout ());
		else
			Terminate ();
	}

	namespace
	{
		constexpr std::string_view IRC_ERR_UNAVAILABLE
			= ":ircserver.i2p 499 you :This I2P IRC server is unavailable. It may be down or undergoing "
			  "maintenance. Please try again later.\r\n";
		constexpr std::string_view IRC_ERR_REGISTRATION = ":ircserver.i2p 499 you :Bad registration.\r\n";
		constexpr std::string_view IRC_ERR_TIMEOUT = ":ircserver.i2p 499 you :Timeout registering.\r\n";
		constexpr std::string_view IRC_ERR_EOF = ":ircserver.i2p 499 you :EOF while registering.\r\n";
	} // namespace

	I2PTunnelConnectionIRC::I2PTunnelConnectionIRC (std::shared_ptr<I2PService> owner,
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target,
		const std::string & webircpass, std::shared_ptr<boost::asio::ssl::context> sslCtx)
		: I2PTunnelConnection (owner, stream, target, sslCtx)
		, m_From (stream ? stream->GetRemoteIdentity () : nullptr)
		, m_Options (
			  [&webircpass] ()
			  {
				  IRCServerOptions options;
				  options.webircPassword = webircpass;
				  options.method = webircpass.empty () ? IRCServerMethod::eUser : IRCServerMethod::eWebirc;
				  return options;
			  }())
	{
		std::string error;
		if (!ValidateIRCServerOptions (m_Options, error)) throw std::invalid_argument (error);
		if (m_Options.cloakKey.empty ())
			i2p::crypto::FillRandomBytes (m_CloakKey);
		else
		{
			m_CloakKey = DeriveIRCServerCloakKey (m_Options.cloakKey);
			OPENSSL_cleanse (m_Options.cloakKey.data (), m_Options.cloakKey.size ());
			m_Options.cloakKey.clear ();
		}
	}

	I2PTunnelConnectionIRC::I2PTunnelConnectionIRC (std::shared_ptr<I2PService> owner,
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target,
		IRCServerOptions options, std::shared_ptr<boost::asio::ssl::context> sslCtx)
		: I2PTunnelConnection (owner, stream, target, sslCtx)
		, m_From (stream ? stream->GetRemoteIdentity () : nullptr)
		, m_Options (std::move (options))
	{
		std::string error;
		if (!ValidateIRCServerOptions (m_Options, error)) throw std::invalid_argument (error);
		if (m_Options.cloakKey.empty ())
			i2p::crypto::FillRandomBytes (m_CloakKey);
		else
		{
			m_CloakKey = DeriveIRCServerCloakKey (m_Options.cloakKey);
			OPENSSL_cleanse (m_Options.cloakKey.data (), m_Options.cloakKey.size ());
			m_Options.cloakKey.clear ();
		}
	}

	I2PTunnelConnectionIRC::I2PTunnelConnectionIRC (std::shared_ptr<I2PService> owner,
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target,
		IRCServerOptions options, const std::array<uint8_t, 32> & cloakKey,
		std::shared_ptr<boost::asio::ssl::context> sslCtx)
		: I2PTunnelConnection (owner, stream, target, sslCtx)
		, m_From (stream ? stream->GetRemoteIdentity () : nullptr)
		, m_Options (std::move (options))
		, m_CloakKey (cloakKey)
	{
		std::string error;
		if (!ValidateIRCServerOptions (m_Options, error)) throw std::invalid_argument (error);
		if (!m_Options.cloakKey.empty ())
		{
			OPENSSL_cleanse (m_Options.cloakKey.data (), m_Options.cloakKey.size ());
			m_Options.cloakKey.clear ();
		}
	}

	I2PTunnelConnectionIRC::~I2PTunnelConnectionIRC ()
	{
		CancelRegistrationTimer ();
		m_Registration.reset ();
		ClearOutput ();
		OPENSSL_cleanse (m_CloakKey.data (), m_CloakKey.size ());
	}

	void I2PTunnelConnectionIRC::ClearOutput ()
	{
		if (!m_OutPacket.empty ())
		{
			OPENSSL_cleanse (m_OutPacket.data (), m_OutPacket.size ());
			m_OutPacket.clear ();
		}
	}

	void I2PTunnelConnectionIRC::CancelRegistrationTimer ()
	{
		if (m_RegistrationTimer) m_RegistrationTimer->cancel ();
		m_RegistrationTimer.reset ();
	}

	std::string I2PTunnelConnectionIRC::BuildCloakedHostname () const
	{
		if (!m_From) return { };
		return FormatIRCServerCloakHost (*m_From, m_CloakKey, m_Options.fakeHostname);
	}

	void I2PTunnelConnectionIRC::ArmRegistrationTimer ()
	{
		if (m_Options.method != IRCServerMethod::eUser || m_RegistrationTimer || m_Terminated) return;
		auto owner = GetOwner ();
		if (!owner) return;
		try
		{
			if (m_RegistrationStarted.time_since_epoch ().count () == 0)
				m_RegistrationStarted = std::chrono::steady_clock::now ();
			m_RegistrationTimer = std::make_unique<boost::asio::steady_timer> (
				owner->GetService (), std::chrono::seconds (IRCServerRegistrationParser::TIMEOUT_SECONDS));
			m_RegistrationTimer->async_wait (
				[weak = weak_from_this ()] (const boost::system::error_code & ec)
				{
					if (ec) return;
					if (auto self = std::static_pointer_cast<I2PTunnelConnectionIRC> (weak.lock ()))
						self->HandleRegistrationTimeout ();
				});
		}
		catch (...)
		{
			m_RegistrationTimer.reset ();
			FailRegistration (IRC_ERR_UNAVAILABLE);
		}
	}

	void I2PTunnelConnectionIRC::HandleRegistrationTimeout ()
	{
		if (m_Terminated || m_Failed || m_RegistrationDone || m_Options.method != IRCServerMethod::eUser) return;
		FailRegistration (IRC_ERR_TIMEOUT);
	}

	void I2PTunnelConnectionIRC::FailRegistration (std::string_view reply)
	{
		if (m_Terminated || m_Failed || m_RegistrationDone) return;
		m_Failed = true;
		CancelRegistrationTimer ();
		m_Registration.reset ();
		ClearOutput ();
		if (reply.empty ()) return Terminate ();
		WriteToStream (reinterpret_cast<const uint8_t *> (reply.data ()), reply.size ());
		Terminate ();
	}

	void I2PTunnelConnectionIRC::CompleteRegistration (std::string & output)
	{
		m_RegistrationDone = true;
		CancelRegistrationTimer ();
		m_Registration.reset ();
		ClearOutput ();
		m_OutPacket.assign (output);
		if (!output.empty ())
		{
			OPENSSL_cleanse (output.data (), output.size ());
			output.clear ();
		}
		if (m_OutPacket.empty ())
		{
			StreamReceive ();
			return;
		}
		I2PTunnelConnection::Write (reinterpret_cast<const uint8_t *> (m_OutPacket.data ()), m_OutPacket.size ());
	}

	void I2PTunnelConnectionIRC::Established ()
	{
		if (m_Options.method == IRCServerMethod::eUser) ArmRegistrationTimer ();
		if (m_Terminated || m_Failed) return;
		I2PTunnelConnection::Established ();
	}

	void I2PTunnelConnectionIRC::OnWriteCompleted ()
	{
		ClearOutput ();
	}

	void I2PTunnelConnectionIRC::OnConnectionEnded ()
	{
		if (m_Terminated || m_Failed || m_RegistrationDone || m_Options.method != IRCServerMethod::eUser) return;
		m_Failed = true;
		CancelRegistrationTimer ();
		m_Registration.reset ();
		ClearOutput ();
		WriteToStream (reinterpret_cast<const uint8_t *> (IRC_ERR_EOF.data ()), IRC_ERR_EOF.size ());
	}

	void I2PTunnelConnectionIRC::Terminate ()
	{
		auto admission = ListenerGuard ();
		if (!m_Terminated)
		{
			m_Terminated = true;
			CancelRegistrationTimer ();
			m_Registration.reset ();
			// The outstanding composed write borrows m_OutPacket until
			// OnWriteCompleted, including after socket cancellation.
			if (!IsWritingSocket ()) ClearOutput ();
		}
		I2PTunnelConnection::Terminate ();
	}

	void I2PTunnelConnectionIRC::Write (const uint8_t * buf, size_t len)
	{
		// Identity is required before formatting any upstream data, including
		// the WEBIRC credential. Never attribute an anonymous stream locally.
		if (m_Terminated || m_Failed || IsClosed ()) return;
		if (!m_From)
		{
			Terminate ();
			return;
		}
		const std::string_view input
			= len && buf ? std::string_view (reinterpret_cast<const char *> (buf), len) : std::string_view { };
		if (m_Options.method == IRCServerMethod::eWebirc && !m_RegistrationDone)
		{
			ClearOutput ();
			if (!m_WebircSent)
			{
				const auto host = BuildCloakedHostname ();
				if (host.empty ())
				{
					FailRegistration (IRC_ERR_UNAVAILABLE);
					return;
				}
				auto command = FormatIRCServerWebIrcCommand (m_Options, host);
				if (command.empty ())
				{
					FailRegistration (IRC_ERR_UNAVAILABLE);
					return;
				}
				m_WebircSent = true;
				m_OutPacket = std::move (command);
			}
			m_OutPacket.append (input);
			if (m_OutPacket.empty ())
			{
				StreamReceive ();
				return;
			}
			I2PTunnelConnection::Write (reinterpret_cast<const uint8_t *> (m_OutPacket.data ()), m_OutPacket.size ());
			return;
		}
		if (m_RegistrationDone)
		{
			ClearOutput ();
			m_OutPacket.assign (input);
			if (m_OutPacket.empty ())
			{
				StreamReceive ();
				return;
			}
			I2PTunnelConnection::Write (reinterpret_cast<const uint8_t *> (m_OutPacket.data ()), m_OutPacket.size ());
			return;
		}
		ArmRegistrationTimer ();
		if (!m_Registration)
		{
			const auto host = BuildCloakedHostname ();
			if (host.empty ())
			{
				FailRegistration (IRC_ERR_UNAVAILABLE);
				return;
			}
			auto started = m_RegistrationStarted.time_since_epoch ().count () ? m_RegistrationStarted
																			  : std::chrono::steady_clock::now ();
			m_Registration = std::make_unique<IRCServerRegistrationParser> (host, started);
		}
		std::string output;
		const auto result = m_Registration->Feed (input, output, std::chrono::steady_clock::now ());
		switch (result)
		{
		case IRCServerRegistrationParser::Result::ePending:
			if (!output.empty ())
			{
				OPENSSL_cleanse (output.data (), output.size ());
				output.clear ();
			}
			StreamReceive ();
			break;
		case IRCServerRegistrationParser::Result::eComplete: CompleteRegistration (output); break;
		case IRCServerRegistrationParser::Result::eTimeout:
			if (!output.empty ()) OPENSSL_cleanse (output.data (), output.size ());
			FailRegistration (IRC_ERR_TIMEOUT);
			break;
		case IRCServerRegistrationParser::Result::eRegistrationError:
			if (!output.empty ()) OPENSSL_cleanse (output.data (), output.size ());
			FailRegistration (IRC_ERR_REGISTRATION);
			break;
		}
	}

	// One accepted local connection waiting for its destination stream.
	// If the listener has TLS, the TLS handshake is bounded by a 15 s
	// timer before any stream is requested; otherwise the stream request
	// starts immediately. On success the socket, optional TLS wire and
	// stream move into an I2PTunnelConnection through ReplaceHandler();
	// failure terminates the handler and closes only what it still owns.
	class I2PClientTunnelHandler : public I2PServiceHandler, public std::enable_shared_from_this<I2PClientTunnelHandler>
	{
	public:
		I2PClientTunnelHandler (std::shared_ptr<I2PService> parent, std::shared_ptr<const Address> address,
			uint16_t destinationPort, std::shared_ptr<boost::asio::ip::tcp::socket> socket,
			std::shared_ptr<TunnelListenerTLS> identity)
			: I2PServiceHandler (parent)
			, m_Address (address)
			, m_DestinationPort (destinationPort)
			, m_Socket (socket)
			, m_Listener (identity ? std::make_shared<TunnelTLSWire> (identity, socket) : nullptr)
		{
		}
		void Handle () override;
		void Terminate () override;

	private:
		void OpenStream ();
		void HandleStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream);
		std::shared_ptr<const Address> m_Address;
		uint16_t m_DestinationPort;
		std::shared_ptr<boost::asio::ip::tcp::socket> m_Socket;
		std::shared_ptr<TunnelTLSWire> m_Listener;
	};

	void I2PClientTunnelHandler::Handle ()
	{
		try
		{
			if (!m_Listener) return OpenStream ();
			std::lock_guard admission (m_Listener->gate);
			auto timer = std::make_shared<boost::asio::steady_timer> (
				m_Listener->stream.get_executor (), std::chrono::seconds (15));
			timer->async_wait (
				[weak = weak_from_this ()] (const boost::system::error_code & ec)
				{
					if (ec) return;
					if (auto self = weak.lock ())
					{
						std::lock_guard lock (self->m_Listener->gate);
						if (self->m_Listener->deadline) self->Terminate ();
					}
				});
			m_Listener->deadline = std::move (timer);
			m_Listener->stream.async_handshake (boost::asio::ssl::stream_base::server,
				[self = shared_from_this ()] (const boost::system::error_code & ec)
				{
					std::lock_guard lock (self->m_Listener->gate);
					if (!self->m_Listener->deadline) return;
					const auto expiry = self->m_Listener->deadline->expiry ();
					self->m_Listener->deadline.reset ();
					if (ec || std::chrono::steady_clock::now () >= expiry) return self->Terminate ();
					try
					{
						self->OpenStream ();
					}
					catch (const std::exception &)
					{
						self->Terminate ();
					}
				});
		}
		catch (const std::exception &)
		{
			Terminate ();
		}
	}

	void I2PClientTunnelHandler::OpenStream ()
	{
		auto owner = GetOwner ();
		if (!owner || !owner->IsRunning ()) return Terminate ();
		std::static_pointer_cast<I2PClientTunnel> (owner)->ActivateForLocalConnection ();
		owner->UpdateLastActivityTime ();
		owner->CreateStream (std::bind (&I2PClientTunnelHandler::HandleStreamRequestComplete, shared_from_this (),
								 std::placeholders::_1),
			m_Address, m_DestinationPort);
	}

	void I2PClientTunnelHandler::HandleStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream)
	{
		if (!stream) return Terminate ();
		std::unique_lock<std::recursive_mutex> admission;
		if (m_Listener) admission = std::unique_lock (m_Listener->gate);
		if (Kill ())
		{
			stream->AsyncClose ();
			return;
		}
		std::shared_ptr<I2PServiceHandler> successor;
		try
		{
			auto owner = std::static_pointer_cast<I2PClientTunnel> (GetOwner ());
			if (owner && m_Socket->is_open ())
			{
				auto connection
					= std::make_shared<I2PTunnelConnection> (owner, m_Socket, stream, owner->FiltersIRC (), m_Listener);
				successor = connection;
				if (owner->ReplaceHandler (shared_from_this (), connection))
				{
					connection->I2PConnect ();
					return;
				}
			}
		}
		catch (const std::exception &)
		{
		}
		if (successor)
			successor->Terminate ();
		else
		{
			boost::system::error_code ignored;
			m_Socket->close (ignored);
			stream->AsyncClose ();
		}
		Done (shared_from_this ());
	}

	void I2PClientTunnelHandler::Terminate ()
	{
		std::unique_lock<std::recursive_mutex> admission;
		if (m_Listener) admission = std::unique_lock (m_Listener->gate);
		if (Kill ()) return;
		if (m_Listener)
			m_Listener->Close ();
		else
		{
			boost::system::error_code ignored;
			m_Socket->close (ignored);
		}
		Done (shared_from_this ());
	}

	// destination is a comma separated list, so one tunnel can serve
	// several servers
	static std::vector<std::string> SplitDestinations (const std::string & destination)
	{
		std::vector<std::string> destinations;
		boost::split (destinations, destination, boost::is_any_of (","), boost::token_compress_on);
		for (auto & it : destinations) boost::trim (it);
		destinations.erase (std::remove (destinations.begin (), destinations.end (), ""), destinations.end ());
		return destinations;
	}

	I2PClientTunnel::I2PClientTunnel (const std::string & name, const std::string & destination,
		const std::string & address, uint16_t port, std::shared_ptr<ClientDestination> localDestination,
		uint16_t destinationPort)
		: TCPIPAcceptor (address, port, localDestination)
		, m_Name (name)
		, m_Destinations (SplitDestinations (destination))
		, m_Addresses (m_Destinations.size ())
		, m_NextAddress (0)
		, m_DestinationPort (destinationPort)
		, m_KeepAliveInterval (0)
	{
	}

	void I2PClientTunnel::SetListenerTLS (std::shared_ptr<TunnelListenerTLS> identity)
	{
		if (!identity || IsRunning () || ListenerTLS ()) throw std::invalid_argument ("Invalid listener identity");
		m_ListenerTLS.Store (std::move (identity));
	}

	void I2PClientTunnel::SetDelayOpen (bool delayOpen)
	{
		if (IsRunning ()) throw std::invalid_argument ("Cannot change delayOpen while running");
		m_DelayOpen.store (delayOpen, std::memory_order_relaxed);
	}

	bool I2PClientTunnel::RotateListenerTLS (
		std::shared_ptr<TunnelListenerTLS> expected, std::shared_ptr<TunnelListenerTLS> replacement)
	{
		return expected && replacement && IsRunning () && replacement->ValidNow ()
			&& m_ListenerTLS.CompareExchangeStrong (expected, std::move (replacement));
	}

	void I2PClientTunnel::Start ()
	{
		if (auto tls = ListenerTLS (); tls && !tls->ValidNow ())
			throw std::runtime_error ("Invalid listener certificate");
		bool delayed = false;
		{
			std::lock_guard lock (m_AddressMutex);
			m_DelayOpenPending.store (false, std::memory_order_relaxed);
			if (m_DelayOpen.load (std::memory_order_relaxed))
			{
				auto destination = GetLocalDestination ();
				if (destination && !destination->IsPublic ()
					&& destination->SetExclusiveDemand (i2p::tunnel::PoolDemand::Suspended, true))
				{
					m_DelayOpenPending.store (true, std::memory_order_relaxed);
					delayed = true;
				}
				else
				{
					LogPrint (eLogWarning, "I2PTunnel: delayOpen ignored for ", m_Name,
						" because its destination is shared, public or unavailable");
				}
			}
		}
		bool started = false;
		try
		{
			// I2PService::Start must observe the suspended demand so its
			// idle policy cannot arm a reduce timer while delayOpen waits.
			TCPIPAcceptor::Start ();
			started = true;
			GetAddress ();
		}
		catch (...)
		{
			if (started)
			{
				try
				{
					Stop ();
				}
				catch (...)
				{
				}
			}
			if (delayed)
			{
				std::lock_guard lock (m_AddressMutex);
				if (m_DelayOpenPending.exchange (false, std::memory_order_relaxed))
				{
					if (auto destination = GetLocalDestination ())
					{
						destination->Acquire ();
						destination->Release ();
					}
				}
			}
			throw;
		}
		std::lock_guard lock (m_AddressMutex);
		if (m_DelayOpenPending.load (std::memory_order_relaxed))
		{
			if (m_KeepAliveTimer)
			{
				m_KeepAliveTimer->cancel ();
				m_KeepAliveTimer = nullptr;
			}
			return;
		}
		if (m_KeepAliveInterval)
		{
			if (!m_KeepAliveTimer)
				m_KeepAliveTimer
					= std::make_shared<boost::asio::steady_timer> (GetLocalDestination ()->GetService ());
			ScheduleKeepAliveTimer ();
		}
	}

	void I2PClientTunnel::ActivateForLocalConnection ()
	{
		std::lock_guard lock (m_AddressMutex);
		if (!m_DelayOpenPending.exchange (false, std::memory_order_relaxed)) return;
		if (auto destination = GetLocalDestination ())
		{
			// Acquire/Release restores shared demand and clears the
			// idle suspension without changing the reference count.
			destination->Acquire ();
			destination->Release ();
		}
		if (IsRunning () && m_KeepAliveInterval)
		{
			if (!m_KeepAliveTimer)
				m_KeepAliveTimer
					= std::make_shared<boost::asio::steady_timer> (GetLocalDestination ()->GetService ());
			ScheduleKeepAliveTimer ();
		}
	}

	void I2PClientTunnel::Stop ()
	{
		TCPIPAcceptor::Stop ();
		std::lock_guard lock (m_AddressMutex);
		if (m_DelayOpenPending.exchange (false, std::memory_order_relaxed))
		{
			if (auto destination = GetLocalDestination ())
			{
				destination->Acquire ();
				destination->Release ();
			}
		}
		for (auto & it : m_Addresses) it = nullptr;
		if (m_KeepAliveTimer)
		{
			m_KeepAliveTimer->cancel ();
			m_KeepAliveTimer = nullptr;
		}
	}

	void I2PClientTunnel::SetKeepAliveInterval (uint32_t keepAliveInterval)
	{
		std::lock_guard lock (m_AddressMutex);
		m_KeepAliveInterval = keepAliveInterval;
	}

	std::shared_ptr<const Address> I2PClientTunnel::GetAddress ()
	{
		std::lock_guard lock (m_AddressMutex);
		// round-robin over the destinations, skipping those we can't resolve,
		// so one dead server doesn't block the tunnel
		for (size_t tried = 0; tried < m_Destinations.size (); tried++)
		{
			auto i = m_NextAddress;
			m_NextAddress = (m_NextAddress + 1) % m_Destinations.size ();
			// A private binding can change between connections.
			m_Addresses[i] = i2p::client::context.GetAddressBook ().GetTunnelAddress (m_Destinations[i]);
			if (!m_Addresses[i]) LogPrint (eLogWarning, "I2PTunnel: Remote destination not found");
			if (m_Addresses[i]) return m_Addresses[i];
		}
		return nullptr;
	}

	std::shared_ptr<I2PServiceHandler> I2PClientTunnel::CreateHandler (
		std::shared_ptr<boost::asio::ip::tcp::socket> socket)
	{
		try
		{
			auto identity = ListenerTLS ();
			if (identity && !identity->ValidNow ()) return nullptr;
			if (auto address = GetAddress ())
				return std::make_shared<I2PClientTunnelHandler> (
					shared_from_this (), address, m_DestinationPort, socket, std::move (identity));
		}
		catch (const std::exception &)
		{
		}
		return nullptr;
	}

	void I2PClientTunnel::ScheduleKeepAliveTimer ()
	{
		if (m_KeepAliveTimer)
		{
			m_KeepAliveTimer->expires_after (std::chrono::seconds (m_KeepAliveInterval));
			// The timer outlives Stop()/destruction of the tunnel, so the
			// completion holds a weak owner instead of raw `this`.
			std::weak_ptr<I2PClientTunnel> weakSelf
				= std::static_pointer_cast<I2PClientTunnel> (weak_from_this ().lock ());
			std::weak_ptr<boost::asio::steady_timer> generation = m_KeepAliveTimer;
			m_KeepAliveTimer->async_wait (
				[weakSelf, generation] (const boost::system::error_code & ecode)
				{
					auto self = weakSelf.lock ();
					if (!self) return;
					std::lock_guard lock (self->m_AddressMutex);
					if (self->m_KeepAliveTimer && self->m_KeepAliveTimer == generation.lock ())
						self->HandleKeepAliveTimer (ecode);
				});
		}
	}

	void I2PClientTunnel::HandleKeepAliveTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted && IsRunning ())
		{
			// Scheduled probes are not user activity. Keep the
			// next check armed without waking a suspended pool.
			if (GetIdleDemand () == i2p::tunnel::PoolDemand::Suspended)
			{
				ScheduleKeepAliveTimer ();
				return;
			}
			// ping every resolved destination, otherwise the spare ones go cold
			for (size_t i = 0; i < m_Addresses.size (); ++i)
			{
				auto & address = m_Addresses[i];
				if (address) address = i2p::client::context.GetAddressBook ().GetTunnelAddress (m_Destinations[i]);
				if (!address || !address->IsValid ()) continue;
				if (address->IsIdentHash ())
					GetLocalDestination ()->SendPing (address->identHash);
				else
					GetLocalDestination ()->SendPing (address->blindedPublicKey);
			}
			ScheduleKeepAliveTimer ();
		}
	}

	I2PServerTunnel::I2PServerTunnel (const std::string & name, const std::string & address, uint16_t port,
		std::shared_ptr<ClientDestination> localDestination, uint16_t inport, bool gzip)
		: I2PService (localDestination)
		, m_IsUniqueLocal (true)
		, m_IsDefaultAcceptor (false)
		, m_Name (name)
		, m_Address (address)
		, m_Port (port)
		, m_LocalPort (inport)
		, m_PortDestination (GetLocalDestination ()->CreateStreamingDestination (inport, gzip))
		, m_IsAccessList (false)
		, m_AccessRejectAction (TunnelAccessRejectAction::eDrop)
		, m_LimitActionConfigured (false)
		, m_Generation (0)
	{
	}

	void I2PServerTunnel::Start ()
	{
		// Invalidate callbacks from a previous run so a restart cannot be
		// disturbed by a late resolver or acceptor completion.
		++m_Generation;
		CancelResolver ();
		CancelTargetResolvers ();
		m_Endpoint.port (m_Port);
		boost::system::error_code ec;
		auto addr = boost::asio::ip::make_address (m_Address, ec);
		if (!ec)
			m_Endpoint.address (addr);
		else if (!Resolve (nullptr))
			LogPrint (eLogWarning, "I2PTunnel: Server tunnel address resolution unavailable for ", m_Name);
		{
			std::lock_guard<std::mutex> lock (m_TargetsMutex);
			m_ResolvedTargets.clear ();
		}
		ResolveTargets ();
		I2PService::Start ();
		try
		{
			Accept ();
			// IsRunning alone does not prove that the streaming
			// listener was acquired. Never publish a replacement
			// that lost admission to an existing default
			// listener.
			if (!HasInstalledAcceptor ()) throw std::runtime_error ("Server listener unavailable");
		}
		catch (...)
		{
			// Roll back only this tunnel's own registrations and
			// handlers; a successor or pre-existing owner stays
			// untouched.
			Stop (true);
			throw;
		}
	}

	bool I2PServerTunnel::HasCurrentPort () const
	{
		auto local = GetLocalDestination ();
		return local && m_PortDestination && local->GetStreamingDestination (m_LocalPort) == m_PortDestination;
	}

	bool I2PServerTunnel::HasInstalledAcceptor () const
	{
		return m_PortAcceptor.token != 0 && HasCurrentPort () && m_PortAcceptor.destination == m_PortDestination
			&& m_PortAcceptor.destination->GetAcceptorToken () == m_PortAcceptor.token;
	}

	void I2PServerTunnel::DetachAcceptor ()
	{
		auto detach = [] (AcceptorInstallation & installation)
		{
			// Only this tunnel's token is removed. A displaced
			// registration belongs to its successor, including the
			// admission, HTTP and rejection policy installed with
			// it.
			if (installation.token && installation.destination)
				installation.destination->RemoveAcceptor (installation.token, true);
			installation.Reset ();
		};
		detach (m_PortAcceptor);
		detach (m_DefaultAcceptor);
	}

	void I2PServerTunnel::Stop ()
	{
		Stop (true);
	}

	void I2PServerTunnel::Stop (bool forced)
	{
		// Close the handler admission barrier first: a connection published
		// after this point sees IsRunning()==false and terminates itself.
		I2PService::Stop ();
		++m_Generation; // invalidates every outstanding completion
		DetachAcceptor ();
		CancelResolver ();
		CancelTargetResolvers ();
		{
			std::lock_guard<std::mutex> lock (m_TargetsMutex);
			m_ResolvedTargets.clear ();
		}
		if (forced || !IsInUse ())
			ClearHandlers ();
		else
			LogPrint (eLogInfo, "I2PTunnel: ", m_Name, " keeps ", GetNumHandlers (),
				" live connection(s) because the stop was not forced");
	}

	bool I2PServerTunnel::Resolve (std::shared_ptr<i2p::stream::Stream> stream)
	{
		std::shared_ptr<boost::asio::ip::tcp::resolver> resolver;
		{
			std::lock_guard<std::mutex> lock (m_ResolverMutex);
			if (m_Resolver) return false; // already resolving
			resolver = std::make_shared<boost::asio::ip::tcp::resolver> (GetService ());
			m_Resolver = resolver;
		}
		std::weak_ptr<I2PServerTunnel> weakSelf = std::static_pointer_cast<I2PServerTunnel> (weak_from_this ().lock ());
		const auto generation = m_Generation.load ();
		try
		{
			resolver->async_resolve (m_Address, "",
				[weakSelf, generation, stream] (
					const boost::system::error_code & ecode, boost::asio::ip::tcp::resolver::results_type endpoints)
				{
					auto self = weakSelf.lock ();
					if (!self || self->m_Generation.load () != generation)
					{
						// The tunnel stopped or restarted while this stream waited
						// for resolution. Never leave the accepted stream unowned.
						if (stream) stream->AbortWithReset ();
						return;
					}
					self->HandleResolve (ecode, std::move (endpoints), stream);
				});
		}
		catch (const std::exception &)
		{
			{
				std::lock_guard<std::mutex> lock (m_ResolverMutex);
				if (m_Resolver == resolver) m_Resolver = nullptr;
			}
			if (stream) stream->AbortWithReset ();
			return false;
		}
		return true;
	}

	void I2PServerTunnel::CancelResolver ()
	{
		std::shared_ptr<boost::asio::ip::tcp::resolver> resolver;
		{
			std::lock_guard<std::mutex> lock (m_ResolverMutex);
			resolver = std::move (m_Resolver);
			m_Resolver = nullptr;
		}
		// Cancelled outside the lock: the aborted completion is posted to the
		// destination's io_context, which may invoke it while this call still
		// runs on the stopping thread.
		if (resolver) resolver->cancel ();
	}

	void I2PServerTunnel::HandleResolve (const boost::system::error_code & ecode,
		boost::asio::ip::tcp::resolver::results_type endpoints, std::shared_ptr<i2p::stream::Stream> stream)
	{
		{
			std::lock_guard<std::mutex> lock (m_ResolverMutex);
			m_Resolver = nullptr;
		}
		if (!ecode)
		{
			if (endpoints.empty ())
			{
				LogPrint (eLogError, "I2PTunnel: Resolver returned no address for ", m_Address);
				if (stream) stream->AbortWithReset ();
				return;
			}
			bool found = false;
			boost::asio::ip::tcp::endpoint ep;
			if (m_LocalAddress)
			{
				for (const auto & it : endpoints)
				{
					ep = it;
					if (!ep.address ().is_unspecified ())
					{
						if (ep.address ().is_v4 ())
						{
							if (m_LocalAddress->is_v4 ()) found = true;
						}
						else if (ep.address ().is_v6 ())
						{
							if (i2p::util::net::IsYggdrasilAddress (ep.address ()))
							{
								if (i2p::util::net::IsYggdrasilAddress (*m_LocalAddress)) found = true;
							}
							else if (m_LocalAddress->is_v6 ())
								found = true;
						}
					}
					if (found) break;
				}
			}
			else
			{
				found = true;
				ep = *endpoints.begin (); // first available
			}
			if (!found)
			{
				LogPrint (eLogError, "I2PTunnel: Unable to resolve ", m_Address, " to compatible address");
				if (stream) stream->AbortWithReset ();
				return;
			}

			auto addr = ep.address ();
			LogPrint (eLogInfo, "I2PTunnel: Server tunnel ", (*endpoints.begin ()).host_name (),
				" has been resolved to ", addr);
			m_Endpoint.address (addr);
			if (stream) Connect (stream, m_Endpoint);
		}
		else
		{
			LogPrint (
				eLogError, "I2PTunnel: Unable to resolve server tunnel address ", m_Address, ": ", ecode.message ());
			if (stream) stream->AbortWithReset ();
		}
	}

	void I2PServerTunnel::ResolveTargets ()
	{
		for (const auto & [localPort, entry] : m_Targets.Entries ())
		{
			boost::system::error_code ec;
			auto address = boost::asio::ip::make_address (entry.host, ec);
			if (!ec)
			{
				std::lock_guard<std::mutex> lock (m_TargetsMutex);
				m_ResolvedTargets[localPort] = boost::asio::ip::tcp::endpoint (address, entry.port);
				continue;
			}
			// A hostname target is resolved asynchronously; a stream arriving
			// before the answer exists is reset instead of blocking the service.
			auto resolver = std::make_shared<boost::asio::ip::tcp::resolver> (GetService ());
			{
				std::lock_guard<std::mutex> lock (m_TargetsMutex);
				m_TargetResolvers.push_back (resolver);
			}
			std::weak_ptr<I2PServerTunnel> weakSelf
				= std::static_pointer_cast<I2PServerTunnel> (weak_from_this ().lock ());
			const auto generation = m_Generation.load ();
			resolver->async_resolve (entry.host, std::to_string (entry.port),
				[weakSelf, generation, localPort] (
					const boost::system::error_code & ecode, boost::asio::ip::tcp::resolver::results_type endpoints)
				{
					auto self = weakSelf.lock ();
					if (!self || self->m_Generation.load () != generation) return;
					self->HandleTargetResolve (ecode, std::move (endpoints), localPort);
				});
		}
	}

	void I2PServerTunnel::CancelTargetResolvers ()
	{
		std::vector<std::shared_ptr<boost::asio::ip::tcp::resolver>> resolvers;
		{
			std::lock_guard<std::mutex> lock (m_TargetsMutex);
			resolvers.swap (m_TargetResolvers);
		}
		for (const auto & resolver : resolvers)
			if (resolver) resolver->cancel ();
	}

	void I2PServerTunnel::HandleTargetResolve (const boost::system::error_code & ecode,
		boost::asio::ip::tcp::resolver::results_type endpoints, uint16_t localPort)
	{
		if (ecode || endpoints.empty ())
		{
			LogPrint (eLogWarning, "I2PTunnel: targetForPort ", localPort, " of ", m_Name,
				" cannot be resolved; streams on that port are reset");
			return;
		}
		std::lock_guard<std::mutex> lock (m_TargetsMutex);
		m_ResolvedTargets[localPort] = *endpoints.begin ();
	}

	bool I2PServerTunnel::SelectTarget (uint16_t localPort, boost::asio::ip::tcp::endpoint & target) const
	{
		auto selection = m_Targets.Select (localPort);
		switch (selection.status)
		{
		case I2PServerTunnelTargetMap::Selection::Status::eTarget:
		{
			std::lock_guard<std::mutex> lock (m_TargetsMutex);
			auto it = m_ResolvedTargets.find (localPort);
			if (it == m_ResolvedTargets.end ()) return false; // not resolved yet
			target = it->second;
			return true;
		}
		case I2PServerTunnelTargetMap::Selection::Status::eReset:
			// Java requires an explicit mapping for the reserved service ports.
			return false;
		case I2PServerTunnelTargetMap::Selection::Status::eDefault: break;
		}
		target = m_Endpoint;
		return true;
	}

	void I2PServerTunnel::SetTargets (const I2PServerTunnelTargetMap & targets)
	{
		m_Targets = targets;
	}

	void I2PServerTunnel::SetAccessList (const std::set<i2p::data::IdentHash> & accessList)
	{
		m_AccessList = accessList;
		m_IsAccessList = true;
	}

	void I2PServerTunnel::SetAccessFilter (
		std::shared_ptr<const FilterDefinition> definition, std::string_view limitAction)
	{
		m_AccessFilterDefinition = std::move (definition);
		if (m_AccessFilterDefinition)
			m_AccessFilter = std::make_shared<TunnelAccessFilter> (m_AccessFilterDefinition);
		else
			m_AccessFilter = nullptr;
		SetLimitAction (limitAction);
	}

	void I2PServerTunnel::SetLimitAction (std::string_view limitAction)
	{
		m_HTTPRejection = false;
		m_HTTPConfig = { };
		if (limitAction.empty ())
		{
			// Filter denials are silent by default; streaming limits keep the
			// historical signed RESET.
			m_AccessRejectAction = TunnelAccessRejectAction::eDrop;
			m_LimitActionConfigured = false;
			return;
		}
		if (limitAction == "reset")
		{
			m_LimitActionConfigured = true;
			m_AccessRejectAction = TunnelAccessRejectAction::eReset;
			return;
		}
		if (limitAction == "drop")
		{
			m_LimitActionConfigured = true;
			m_AccessRejectAction = TunnelAccessRejectAction::eDrop;
			return;
		}
		if (SupportsHTTPRejection ())
		{
			if (limitAction == "http")
				m_HTTPConfig.kind = i2p::stream::HTTPRejectionConfig::Kind::e429;
			else if (limitAction == "http503")
				m_HTTPConfig.kind = i2p::stream::HTTPRejectionConfig::Kind::e503;
			else
			{
				std::string decoded, error;
				if (!i2p::stream::DecodeHTTPRejectionResponse (limitAction, decoded, error))
				{
					LogPrint (eLogWarning, "I2PTunnel: invalid limitAction response for ", m_Name, ": ", error,
						"; using the default reset action for limits and drop for filter denials");
					m_AccessRejectAction = TunnelAccessRejectAction::eDrop;
					m_LimitActionConfigured = false;
					return;
				}
				m_HTTPConfig.kind = i2p::stream::HTTPRejectionConfig::Kind::eCustom;
				m_HTTPConfig.custom = std::move (decoded);
			}
			m_HTTPRejection = true;
			m_LimitActionConfigured = true;
			m_AccessRejectAction = TunnelAccessRejectAction::eDrop;
			return;
		}
		LogPrint (eLogWarning, "I2PTunnel: unsupported limitAction for ", m_Name,
			"; using the default reset action for limits and drop for filter denials");
		m_AccessRejectAction = TunnelAccessRejectAction::eDrop;
		m_LimitActionConfigured = false;
	}

	void I2PServerTunnel::SetLocalAddress (const std::string & localAddress)
	{
		boost::system::error_code ec;
		auto addr = boost::asio::ip::make_address (localAddress, ec);
		if (!ec)
			m_LocalAddress.reset (new boost::asio::ip::address (addr));
		else
			LogPrint (eLogError, "I2PTunnel: Can't set local address ", localAddress);
	}

	bool BackendTLSObservation::Finish (SSL * session, bool complete) noexcept
	{
		auto outcome = Result::Setup;
		if (session && (SSL_get_verify_mode (session) & SSL_VERIFY_PEER))
		{
			switch (SSL_get_verify_result (session))
			{
			case X509_V_OK:
				outcome = complete && SSL_is_init_finished (session) ? Result::Verified : Result::Handshake;
				break;
			case X509_V_ERR_HOSTNAME_MISMATCH:
			case X509_V_ERR_IP_ADDRESS_MISMATCH: outcome = Result::Identity; break;
			case X509_V_ERR_CERT_HAS_EXPIRED:
			case X509_V_ERR_CERT_NOT_YET_VALID: outcome = Result::Time; break;
			default: outcome = Result::Trust;
			}
		}
		Record (outcome);
		// Concurrent handshakes share a display slot only. Never read
		// another connection's outcome to authorize this stream.
		return outcome == Result::Verified;
	}

	std::string BackendTLSObservation::Snapshot () const
	{
		std::string prefix = m_Custom ? "backend|private|" : "backend|system|";
		switch (m_Result.load ())
		{
		case Result::Idle: return prefix + "idle";
		case Result::Setup: return prefix + "setup";
		case Result::Connect: return prefix + "connect";
		case Result::Timeout: return prefix + "timeout";
		case Result::Handshake: return prefix + "handshake";
		case Result::Trust: return prefix + "trust";
		case Result::Time: return prefix + "time";
		case Result::Identity: return prefix + "identity";
		case Result::Verified: return prefix + "verified";
		}
		return { };
	}

	void I2PServerTunnel::EnableBackendTLS (const std::string & caFile)
	{
		auto ctx = std::make_shared<boost::asio::ssl::context> (boost::asio::ssl::context::tls_client);
		if (SSL_CTX_set_min_proto_version (ctx->native_handle (), TLS1_2_VERSION) != 1)
			throw std::runtime_error ("Unable to require TLS 1.2 for tunnel backend");
		ctx->set_verify_mode (boost::asio::ssl::verify_peer);
		if (caFile.empty ())
			ctx->set_default_verify_paths ();
		else
		{
			if (caFile.find ('\0') != std::string::npos || !std::filesystem::path (caFile).is_absolute ())
				throw std::runtime_error ("Tunnel CA file requires an absolute path");
			ctx->load_verify_file (caFile);
		}
		m_BackendTLS = std::make_shared<BackendTLSObservation> (!caFile.empty ());
		m_SSLCtx = std::move (ctx);
	}

	bool I2PServerTunnel::ConfigureBackendTLS (SSL * ssl, uint16_t localPort) const
	{
		if (!ssl || !m_SSLCtx || SSL_get_SSL_CTX (ssl) != m_SSLCtx->native_handle ()
			|| !(SSL_get_verify_mode (ssl) & SSL_VERIFY_PEER))
			return false;
		// Preserve the original DNS authority across resolution. HTTP
		// rewrites must never select the TLS peer or its SNI.
		const auto selected = m_Targets.Select (localPort);
		if (selected.status == I2PServerTunnelTargetMap::Selection::Status::eReset) return false;
		const auto & host
			= selected.status == I2PServerTunnelTargetMap::Selection::Status::eTarget ? selected.host : m_Address;
		if (host.empty () || host.size () > 253 || host.find ('\0') != std::string::npos) return false;
		boost::system::error_code ec;
		const auto ip = boost::asio::ip::make_address (host, ec);
		if (!ec)
		{
			auto bindIP = [ssl] (const auto & bytes)
			{ return X509_VERIFY_PARAM_set1_ip (SSL_get0_param (ssl), bytes.data (), bytes.size ()) == 1; };
			return ip.is_v4 () ? bindIP (ip.to_v4 ().to_bytes ()) : bindIP (ip.to_v6 ().to_bytes ());
		}
		if (host.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.")
				!= std::string::npos
			|| SSL_set_tlsext_host_name (ssl, host.c_str ()) != 1)
			return false;
#if I2PD_HAVE_SSL_SET1_DNSNAME
		return SSL_set1_dnsname (ssl, host.c_str ()) == 1;
#elif I2PD_HAVE_SSL_SET1_HOST
		return SSL_set1_host (ssl, host.c_str ()) == 1;
#else
#error "No TLS hostname verification API is available"
#endif
	}

	void I2PServerTunnel::Accept ()
	{
		if (!IsRunning () || !HasCurrentPort ())
		{
			LogPrint (eLogError, "I2PTunnel: Server streaming port unavailable");
			return;
		}
		if (m_LocalPort)
		{
			// Ports created after ClientDestination::Start need their
			// own cleanup timer and final packet retention. The registry
			// owns the port across listener replacements and active drains.
			m_PortDestination->Start ();
			// A port-specific tunnel owns only its own streaming port. It used
			// to become the default acceptor when the destination had none and
			// then received every unregistered port.
			InstallAcceptor (m_PortDestination);
			if (m_IsDefaultAcceptor && HasInstalledAcceptor ())
			{
				// Explicit `defaultacceptor=true` also claims the default
				// streaming destination, taking it over deterministically.
				auto localDestination = GetLocalDestination ();
				auto defaultDestination
					= localDestination ? localDestination->GetDefaultStreamingDestination () : nullptr;
				if (defaultDestination && defaultDestination != m_PortDestination)
				{
					InstallAcceptor (defaultDestination);
				}
			}
			return;
		}
		// Armed one-shot acceptors do not occupy the persistent owner
		// slot: a server tunnel may install its own persistent callback
		// while an ACCEPT waiter is queued.
		if (!m_PortAcceptor.token && !m_IsDefaultAcceptor && m_PortDestination->GetAcceptorToken () != 0)
		{
			LogPrint (
				eLogWarning, "I2PTunnel: ", m_Name, " does not take over an acceptor that another tunnel already owns");
			return;
		}
		InstallAcceptor (m_PortDestination);
	}

	void I2PServerTunnel::InstallAcceptor (const std::shared_ptr<i2p::stream::StreamingDestination> & destination)
	{
		if (!destination) return;
		// The acceptor outlives an unforced stop, so it holds a weak owner
		// and the generation it was installed in. A late invocation for a
		// stopped tunnel answers with a RESET instead of touching freed
		// memory.
		std::weak_ptr<I2PServerTunnel> weakSelf = std::static_pointer_cast<I2PServerTunnel> (weak_from_this ().lock ());
		const auto generation = m_Generation.load ();
		AcceptorInstallation * slot = destination == m_PortDestination ? &m_PortAcceptor : &m_DefaultAcceptor;
		i2p::stream::StreamingDestination::Acceptor replaced;
		auto policy = BuildAdmissionPolicy ();
		auto token = destination->SetAcceptorWithPolicy (
			[weakSelf, generation] (std::shared_ptr<i2p::stream::Stream> stream)
			{
				auto self = weakSelf.lock ();
				if (!self || self->m_Generation.load () != generation || !self->HasCurrentPort ())
				{
					if (stream) stream->AbortWithReset ();
					return;
				}
				self->HandleAccept (stream);
			},
			policy, &replaced);
		if (!token)
		{
			slot->Reset ();
			return;
		}
		slot->destination = destination;
		slot->token = token;
		if (replaced)
			LogPrint (eLogDebug, "I2PTunnel: ", m_Name, " took over an existing acceptor on port ",
				destination->GetLocalPort ());
	}

	i2p::stream::StreamingDestination::AcceptorPolicy I2PServerTunnel::BuildAdmissionPolicy ()
	{
		i2p::stream::StreamingDestination::AcceptorPolicy policy;
		auto filter = m_AccessFilter;
		const auto filterAction = m_AccessRejectAction == TunnelAccessRejectAction::eReset
			? i2p::stream::StreamAdmission::eReset
			: i2p::stream::StreamAdmission::eDrop;
		if (m_LimitActionConfigured) policy.rejectionAction = filterAction;
		if (m_HTTPRejection)
		{
			// Only tunnel lifecycle authority gates the HTTP reply. Filter
			// and access-list decisions are applied by the streaming
			// admission path, so a filter denial still follows the
			// configured HTTP limitAction with Retry-After zero.
			std::weak_ptr<I2PServerTunnel> weak = std::static_pointer_cast<I2PServerTunnel> (shared_from_this ());
			policy.httpAllow = [weak, generation = m_Generation.load ()] (const i2p::data::IdentHash &, uint16_t)
			{
				auto tunnel = weak.lock ();
				return tunnel && tunnel->IsRunning () && tunnel->m_Generation.load () == generation
					&& tunnel->HasCurrentPort ();
			};
			policy.httpConfig = m_HTTPConfig;
		}
		if (filter)
		{
			policy.admission
				= [filter, filterAction] (const i2p::data::IdentHash & peer, uint16_t) -> i2p::stream::StreamAdmission
			{
				// Only the outcome is visible to the log; the
				// definition, the file entries and the peer
				// identity stay out of it.
				auto decision = filter->EvaluateNow (peer);
				return decision.allow ? i2p::stream::StreamAdmission::eAllow : filterAction;
			};
			policy.authenticateAdmission = filter->GetDefinition ()->IsJavaV1 ();
		}
		return policy;
	}

	// Server-side admission of one accepted I2P stream. The filter
	// predicate has already run inside the SYN path when one is
	// configured; this function only repeats the legacy access-list check
	// that has no predicate equivalent, refuses a stream when the tunnel
	// stopped between the acceptor dispatch and this call, and selects the
	// local target for the port the stream arrived on. Every refusal
	// answers with one signed RESET instead of leaving an accepted stream
	// unowned, and a target that is a host name is resolved asynchronously
	// so no blocking lookup runs on the service thread.
	void I2PServerTunnel::HandleAccept (std::shared_ptr<i2p::stream::Stream> stream)
	{
		if (!stream) return;
		if (!IsRunning ())
		{
			// The tunnel was stopped between the acceptor dispatch and this
			// call; refuse the stream instead of leaving it unowned.
			stream->AbortWithReset ();
			return;
		}
		if (m_IsAccessList && !m_AccessFilter)
		{
			// Legacy inline accesslist/whitelist: a secondary check for the
			// case where no filterDefinition replaced it.
			auto identity = stream->GetRemoteIdentity ();
			if (!identity || !m_AccessList.count (identity->GetIdentHash ()))
			{
				LogPrint (eLogWarning, "I2PTunnel: An incoming address is not in the white list; connection reset");
				stream->AbortWithReset ();
				return;
			}
		}
		boost::asio::ip::tcp::endpoint target;
		if (!SelectTarget (stream->GetLocalPort (), target))
		{
			LogPrint (eLogWarning, "I2PTunnel: ", m_Name, " has no local target for accepted port ",
				stream->GetLocalPort (), "; connection reset");
			stream->AbortWithReset ();
			return;
		}
		if (!target.address ().is_unspecified ())
			Connect (stream, target);
		else if (!Resolve (stream))
		{
			LogPrint (eLogWarning, "I2PTunnel: Address ", m_Address, " can't be resolved. Incoming connection dropped");
			stream->AbortWithReset ();
		}
	}

	void I2PServerTunnel::Connect (
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target)
	{
		// new connection
		std::shared_ptr<I2PTunnelConnection> conn;
		try
		{
			conn = CreateI2PConnection (stream, target);
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "I2PTunnel: Backend connection setup failed");
		}
		if (!conn)
		{
			if (stream) stream->AbortWithReset ();
			return;
		}
		if (!AdmitSession (conn) || !IsRunning ())
		{
			// A full listener or a concurrent stop leaves this
			// path responsible for terminating the connection.
			conn->Terminate ();
			return;
		}
		try
		{
			if (m_LocalAddress)
				conn->Connect (*m_LocalAddress);
			else
				conn->Connect (m_IsUniqueLocal);
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "I2PTunnel: Backend connection initiation failed");
			conn->Terminate ();
		}
	}

	std::shared_ptr<I2PTunnelConnection> I2PServerTunnel::CreateI2PConnection (
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target)
	{
		return std::make_shared<I2PTunnelConnection> (shared_from_this (), stream, target, m_SSLCtx);
	}

	I2PServerTunnelHTTP::I2PServerTunnelHTTP (const std::string & name, const std::string & address, uint16_t port,
		std::shared_ptr<ClientDestination> localDestination, const std::string & host, uint16_t inport, bool gzip,
		bool i2pheaders, uint16_t proxyPort, bool keepAlive)
		: I2PServerTunnel (name, address, port, localDestination, inport, gzip)
		, m_I2PHeaders (i2pheaders)
		, m_KeepAlive (keepAlive)
		, m_Policy (std::make_shared<I2PServerTunnelHTTPPolicy> ())
		, m_ProxyPort (proxyPort)
	{
		std::string normalized;
		if (!NormalizeHostHeaderValue (host, normalized))
			throw std::invalid_argument ("Invalid server tunnel hostoverride");
		m_Host = std::move (normalized);
		m_Policy->SetHostOverride (m_Host);
	}

	void I2PServerTunnelHTTP::Start ()
	{
		if (!m_ProxyPort) return I2PServerTunnel::Start ();
		if (IsRunning () && HasBoundProxy ())
		{
			// A live local proxy can outlast the public registration.
			if (HasInstalledAcceptor ()) return;
			Stop (true);
			throw std::runtime_error ("Paired server unavailable");
		}

		// A mapped backend must never expose our proxy through
		// the public server. Reject aliases before DNS resolution.
		if (m_ProxyPort == GetPort ()
			|| std::ranges::any_of (
				GetTargets ().Entries (), [this] (const auto & target) { return target.second.port == m_ProxyPort; }))
			throw std::invalid_argument ("Proxy and HTTP backend ports must differ");

		class PairedProxy final : public i2p::proxy::HTTPProxy
		{
		public:
			using HTTPProxy::HTTPProxy;
			bool ReuseAddress () const override { return false; }
		};
		// Each start allocates a fresh listener. Pending accepts
		// from an old generation cannot reach its successor.
		m_Proxy = std::make_shared<PairedProxy> (
			GetName (), "127.0.0.1", m_ProxyPort, "", false, false, GetLocalDestination ());
		try
		{
			m_Proxy->SetSessionLimit (SessionLimit ());
			m_Proxy->Start ();
			I2PServerTunnel::Start ();
			if (!HasInstalledAcceptor ()) throw std::runtime_error ("Paired server unavailable");
		}
		catch (...)
		{
			Stop (true);
			throw;
		}
	}

	void I2PServerTunnelHTTP::Stop (bool forced)
	{
		if (auto proxy = std::move (m_Proxy)) proxy->Stop ();
		I2PServerTunnel::Stop (forced);
	}

	void I2PServerTunnelHTTP::SetHostOverride (const std::string & host)
	{
		std::string normalized;
		if (!NormalizeHostHeaderValue (host, normalized))
			throw std::invalid_argument ("Invalid server tunnel hostoverride");
		m_Policy->SetHostOverride (normalized);
		m_Host = std::move (normalized);
	}

	bool I2PServerTunnelHTTP::SetSpoofedHost (uint16_t port, const std::string & host, std::string & error)
	{
		return m_Policy->SetSpoofedHost (port, host, error);
	}

	void I2PServerTunnelHTTP::SetRejectInproxy (bool reject)
	{
		m_Policy->SetRejectInproxy (reject);
	}

	void I2PServerTunnelHTTP::SetRejectReferer (bool reject)
	{
		m_Policy->SetRejectReferer (reject);
	}

	bool I2PServerTunnelHTTP::SetRejectUserAgents (const std::string & list, std::string & error)
	{
		return m_Policy->SetRejectUserAgents (list, error);
	}

	void I2PServerTunnelHTTP::SetPostLimit (int perWindow)
	{
		m_Policy->SetPostLimit (perWindow);
	}

	std::shared_ptr<I2PTunnelConnection> I2PServerTunnelHTTP::CreateI2PConnection (
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target)
	{
		if (!stream) return nullptr;
		std::string identityHeaders;
		if (m_I2PHeaders)
		{
			auto from = stream->GetRemoteIdentity ();
			if (!from) return nullptr;
			std::stringstream ss;
			ss << X_I2P_DEST_B32 << ": " << context.GetAddressBook ().ToAddress (from->GetIdentHash ()) << "\r\n";
			ss << X_I2P_DEST_HASH << ": " << from->GetIdentHash ().ToBase64 () << "\r\n";
			ss << X_I2P_DEST_B64 << ": " << from->ToBase64 () << "\r\n";
			identityHeaders = ss.str ();
		}
		// `spoofedhost.&lt;port&gt;` wins over the `hostoverride` fallback
		// for the port the client connected to.
		const auto host = m_Policy->HostFor (stream->GetLocalPort ()); // stream already checked above
		return std::make_shared<I2PServerTunnelConnectionHTTP> (
			shared_from_this (), stream, target, host, identityHeaders, GetSSLCtx (), m_Policy, m_KeepAlive);
	}

	I2PServerTunnelIRC::I2PServerTunnelIRC (const std::string & name, const std::string & address, uint16_t port,
		std::shared_ptr<ClientDestination> localDestination, const std::string & webircpass, uint16_t inport, bool gzip)
		: I2PServerTunnelIRC (
			  name, address, port, std::move (localDestination),
			  [&webircpass] ()
			  {
				  IRCServerOptions options;
				  options.webircPassword = webircpass;
				  options.method = webircpass.empty () ? IRCServerMethod::eUser : IRCServerMethod::eWebirc;
				  return options;
			  }(),
			  inport, gzip)
	{
	}

	I2PServerTunnelIRC::I2PServerTunnelIRC (const std::string & name, const std::string & address, uint16_t port,
		std::shared_ptr<ClientDestination> localDestination, IRCServerOptions options, uint16_t inport, bool gzip)
		: I2PServerTunnel (name, address, port, std::move (localDestination), inport, gzip)
		, m_Options (std::move (options))
	{
		std::string error;
		if (!ValidateIRCServerOptions (m_Options, error)) throw std::invalid_argument (error);
		if (m_Options.cloakKey.empty ())
			i2p::crypto::FillRandomBytes (m_CloakKey);
		else
		{
			m_CloakKey = DeriveIRCServerCloakKey (m_Options.cloakKey);
			OPENSSL_cleanse (m_Options.cloakKey.data (), m_Options.cloakKey.size ());
			m_Options.cloakKey.clear ();
		}
	}

	I2PServerTunnelIRC::~I2PServerTunnelIRC ()
	{
		OPENSSL_cleanse (m_CloakKey.data (), m_CloakKey.size ());
	}

	std::shared_ptr<I2PTunnelConnection> I2PServerTunnelIRC::CreateI2PConnection (
		std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target)
	{
		if (!stream || !stream->GetRemoteIdentity ()) return nullptr;
		return std::make_shared<I2PTunnelConnectionIRC> (
			shared_from_this (), stream, target, m_Options, m_CloakKey, GetSSLCtx ());
	}

	// ---------------------------------------------------------------
	// targetForPort map
	// ---------------------------------------------------------------

	bool I2PServerTunnelTargetMap::Add (uint16_t localPort, std::string host, uint16_t port, std::string & error)
	{
		error.clear ();
		if (localPort == 0)
		{
			error = "local port must not be zero";
			return false;
		}
		if (host.empty () || host.size () > FilterDefinition::MAX_TARGET_LENGTH
			|| std::any_of (host.begin (), host.end (), [] (unsigned char ch) { return ch <= 0x20 || ch == 0x7f; }))
		{
			error = "invalid target host";
			return false;
		}
		if (!port)
		{
			error = "target port must not be zero";
			return false;
		}
		if (m_Targets.size () >= I2P_SERVER_TUNNEL_MAX_PORT_TARGETS && !m_Targets.contains (localPort))
		{
			error = "too many targetForPort entries";
			return false;
		}
		m_Targets[localPort] = Entry { std::move (host), port };
		return true;
	}

	bool I2PServerTunnelTargetMap::AddSpec (uint16_t localPort, std::string_view specification, std::string & error)
	{
		if (specification.empty () || specification.size () > 2 * FilterDefinition::MAX_TARGET_LENGTH)
		{
			error = "invalid targetForPort value";
			return false;
		}
		std::string host;
		std::string_view portText;
		if (specification.front () == '[')
		{
			auto bracket = specification.find (']');
			if (bracket == std::string_view::npos || bracket + 1 >= specification.size ()
				|| specification[bracket + 1] != ':')
			{
				error = "invalid targetForPort value";
				return false;
			}
			host.assign (specification.substr (1, bracket - 1));
			portText = specification.substr (bracket + 2);
		}
		else
		{
			auto colon = specification.rfind (':');
			if (colon == std::string_view::npos)
			{
				error = "invalid targetForPort value";
				return false;
			}
			host.assign (specification.substr (0, colon));
			portText = specification.substr (colon + 1);
		}
		if (portText.empty () || portText.size () > 5)
		{
			error = "invalid targetForPort value";
			return false;
		}
		uint32_t port = 0;
		for (char ch : portText)
		{
			if (ch < '0' || ch > '9')
			{
				error = "invalid targetForPort value";
				return false;
			}
			port = port * 10 + static_cast<uint32_t> (ch - '0');
		}
		if (!port || port > 65535)
		{
			error = "invalid targetForPort value";
			return false;
		}
		return Add (localPort, std::move (host), static_cast<uint16_t> (port), error);
	}

	I2PServerTunnelTargetMap::Selection I2PServerTunnelTargetMap::Select (uint16_t acceptedLocalPort) const
	{
		Selection selection;
		auto it = m_Targets.find (acceptedLocalPort);
		if (it != m_Targets.end ())
		{
			selection.status = Selection::Status::eTarget;
			selection.host = it->second.host;
			selection.port = it->second.port;
			return selection;
		}
		if (IsReservedLocalPort (acceptedLocalPort))
		{
			selection.status = Selection::Status::eReset;
			return selection;
		}
		selection.status = Selection::Status::eDefault;
		return selection;
	}

	// ---------------------------------------------------------------
	// HTTP request policy
	// ---------------------------------------------------------------

	namespace
	{
		char ToLowerAscii (char ch)
		{
			return ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch;
		}

		bool HeaderNameEquals (std::string_view name, std::string_view expected)
		{
			if (name.size () != expected.size ()) return false;
			for (size_t i = 0; i < name.size (); ++i)
				if (ToLowerAscii (name[i]) != ToLowerAscii (expected[i])) return false;
			return true;
		}

		bool IsPostMethod (std::string_view header)
		{
			auto end = header.find_first_of (" \t\r\n");
			auto method = header.substr (0, end == std::string_view::npos ? header.size () : end);
			return HeaderNameEquals (method, "POST") || HeaderNameEquals (method, "PUT");
		}
	}

	void I2PServerTunnelHTTPPolicy::SetHostOverride (std::string host)
	{
		std::string normalized;
		if (!NormalizeHostHeaderValue (host, normalized))
			throw std::invalid_argument ("Invalid server tunnel hostoverride");
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_HostOverride = std::move (normalized);
	}

	bool I2PServerTunnelHTTPPolicy::SetSpoofedHost (uint16_t port, std::string host, std::string & error)
	{
		error.clear ();
		if (!port)
		{
			error = "spoofedHost port must not be zero";
			return false;
		}
		std::string normalized;
		if (!NormalizeHostHeaderValue (host, normalized) || normalized.empty ())
		{
			error = "invalid spoofedHost value";
			return false;
		}
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (m_SpoofedHosts.size () >= MAX_SPOOFED_HOSTS && !m_SpoofedHosts.contains (port))
		{
			error = "too many spoofedHost entries";
			return false;
		}
		m_SpoofedHosts[port] = std::move (normalized);
		return true;
	}

	std::string I2PServerTunnelHTTPPolicy::HostFor (uint16_t port) const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		auto it = m_SpoofedHosts.find (port);
		if (it != m_SpoofedHosts.end ()) return it->second;
		return m_HostOverride;
	}

	bool I2PServerTunnelHTTPPolicy::SetRejectUserAgents (std::string_view list, std::string & error)
	{
		error.clear ();
		std::vector<std::string> patterns;
		size_t start = 0;
		while (start <= list.size ())
		{
			auto comma = list.find (',', start);
			auto item = list.substr (start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
			while (!item.empty () && (item.front () == ' ' || item.front () == '\t')) item.remove_prefix (1);
			while (!item.empty () && (item.back () == ' ' || item.back () == '\t')) item.remove_suffix (1);
			if (!item.empty ())
			{
				if (item.size () > MAX_PATTERN_LENGTH)
				{
					error = "rejectUserAgents pattern too long";
					return false;
				}
				if (patterns.size () >= MAX_REJECT_USER_AGENTS)
				{
					error = "too many rejectUserAgents patterns";
					return false;
				}
				std::string lower;
				lower.reserve (item.size ());
				for (char ch : item) lower.push_back (ToLowerAscii (ch));
				patterns.push_back (std::move (lower));
			}
			if (comma == std::string_view::npos) break;
			start = comma + 1;
		}
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_RejectUserAgents = std::move (patterns);
		return true;
	}

	void I2PServerTunnelHTTPPolicy::SetPostLimit (int perWindow)
	{
		if (perWindow < 0) perWindow = 0;
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_PostLimit = perWindow;
	}

	void I2PServerTunnelHTTPPolicy::SetPostPolicy (int total, int perPeer, int window, int peerBan, int totalBan)
	{
		if (total < 0 || perPeer < 0 || window < 1 || window > 86400 || peerBan < 0 || peerBan > 86400 || totalBan < 0
			|| totalBan > 86400)
			throw std::invalid_argument ("Invalid server POST policy");
		std::lock_guard lock (m_Mutex);
		m_PostLimit = total;
		m_PerPeer = perPeer;
		m_Window = static_cast<uint64_t> (window);
		m_PeerBan = static_cast<uint64_t> (peerBan);
		m_TotalBan = static_cast<uint64_t> (totalBan);
	}

	// Header policy and POST/PUT throttle share one lock. The first
	// request after the window resets totals and per-origin counts while
	// retaining active per-origin bans; when per-peer throttling is
	// active a missing authenticated origin is refused rather than
	// pooled into a shared bucket, and a full origin table does not
	// evict another peer's ban. Header bytes are only inspected and
	// never logged.
	I2PServerTunnelRequestDecision I2PServerTunnelHTTPPolicy::Check (
		std::string_view header, uint64_t nowSeconds, const i2p::data::IdentHash * origin)
	{
		const bool isPost = IsPostMethod (header);
		std::lock_guard<std::mutex> lock (m_Mutex);
		const auto trimOws = [] (std::string_view text)
		{
			while (!text.empty () && (text.front () == ' ' || text.front () == '\t')) text.remove_prefix (1);
			while (!text.empty () && (text.back () == ' ' || text.back () == '\t')) text.remove_suffix (1);
			return text;
		};
		const auto startsWithIgnoreCase = [] (std::string_view text, std::string_view prefix)
		{
			if (text.size () < prefix.size ()) return false;
			for (size_t i = 0; i < prefix.size (); ++i)
				if (ToLowerAscii (text[i]) != ToLowerAscii (prefix[i])) return false;
			return true;
		};
		size_t pos = 0;
		bool requestLine = true;
		bool sawUserAgent = false;
		bool rejectsMissingUserAgent = false;
		for (const auto & pattern : m_RejectUserAgents)
			if (pattern == "none") rejectsMissingUserAgent = true;
		while (pos < header.size ())
		{
			auto end = header.find ('\n', pos);
			auto line = header.substr (pos, end == std::string_view::npos ? std::string_view::npos : end - pos);
			if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
			pos = end == std::string_view::npos ? header.size () : end + 1;
			if (requestLine)
			{
				requestLine = false;
				continue;
			}
			if (line.empty ()) break;
			auto colon = line.find (':');
			if (colon == std::string_view::npos) continue;
			auto name = trimOws (line.substr (0, colon));
			auto value = trimOws (line.substr (colon + 1));
			if (m_RejectInproxy
				&& (HeaderNameEquals (name, "X-Forwarded-For") || HeaderNameEquals (name, "X-Forwarded-Server")
					|| HeaderNameEquals (name, "X-Forwarded-Host") || HeaderNameEquals (name, "Via")
					|| HeaderNameEquals (name, "Forwarded")))
				return I2PServerTunnelRequestDecision::eForbidden;
			// Java rejects only absolute Referer URIs; a relative local
			// referer is harmless and stays allowed.
			if (m_RejectReferer && HeaderNameEquals (name, "Referer")
				&& (startsWithIgnoreCase (value, "http://") || startsWithIgnoreCase (value, "https://")))
				return I2PServerTunnelRequestDecision::eForbidden;
			if (HeaderNameEquals (name, "User-Agent"))
			{
				sawUserAgent = true;
				if (m_RejectUserAgents.empty ()) continue;
				std::string lower;
				lower.reserve (value.size ());
				for (char ch : value) lower.push_back (ToLowerAscii (ch));
				// The proxy's own anonymity User-Agent is exempt, as in
				// Java; the special `none` token matches an absent header
				// below rather than a substring.
				if (lower.starts_with ("myob")) continue;
				for (const auto & pattern : m_RejectUserAgents)
					if (pattern != "none" && lower.find (pattern) != std::string::npos)
						return I2PServerTunnelRequestDecision::eForbidden;
			}
		}
		if (!sawUserAgent && rejectsMissingUserAgent) return I2PServerTunnelRequestDecision::eForbidden;
		if (isPost && (m_PostLimit || m_PerPeer))
		{
			const auto deny = [this]
			{
				if (m_PostDenied != UINT32_MAX) ++m_PostDenied;
				return I2PServerTunnelRequestDecision::eTooManyRequests;
			};
			if (nowSeconds < m_BlockedUntil || nowSeconds < m_PostWindowStart) return deny ();
			if (!m_WindowActive || nowSeconds - m_PostWindowStart >= m_Window)
			{
				m_WindowActive = true;
				m_PostWindowStart = nowSeconds;
				m_PostCount = 0;
				std::erase_if (
					m_Origins, [nowSeconds] (const auto & item) { return item.second.blockedUntil <= nowSeconds; });
				for (auto & item : m_Origins) item.second.count = 0;
			}
			if (m_PostLimit && m_PostCount >= static_cast<uint32_t> (m_PostLimit))
			{
				if (!m_BlockedUntil || m_BlockedUntil <= m_PostWindowStart) m_BlockedUntil = nowSeconds + m_TotalBan;
				return deny ();
			}
			if (m_PerPeer)
			{
				// Only the authenticated stream can supply this key.
				// Never let an origin evict another peer's active ban.
				if (!origin || (m_Origins.size () >= 4096 && !m_Origins.contains (*origin))) return deny ();
				auto & peer = m_Origins[*origin];
				if (peer.blockedUntil > nowSeconds) return deny ();
				if (peer.count >= m_PerPeer)
				{
					if (!peer.blockedUntil || peer.blockedUntil <= m_PostWindowStart)
						peer.blockedUntil = nowSeconds + m_PeerBan;
					return deny ();
				}
				++peer.count;
			}
			if (m_PostLimit) ++m_PostCount;
		}
		return I2PServerTunnelRequestDecision::eAllow;
	}
}
}
